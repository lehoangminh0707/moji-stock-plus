#pragma once

#include "settings.h"

#include <esp_log.h>
#include <esp_timer.h>

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <mutex>
#include <string>
#include <vector>

namespace moji_wellness {

inline constexpr const char* kTag = "MojiWellness";
inline constexpr const char* kNvsNs = "moji_well";
inline constexpr size_t kMaxCustomReminders = 10;

enum class AlertKind { None, Break, Water, Move, Eyes, Focus, Custom };
enum class BreathPhase { Inhale, Hold, Exhale, Rest };

struct ActiveAlert {
    bool active = false;
    AlertKind kind = AlertKind::None;
    std::string tag;
    std::string title;
    std::string body;
    std::string hint;
    uint32_t accent_hex = 0x38BDF8;
    int remaining_show_sec = 0;
};

struct BreathingSnapshot {
    bool active = false;
    BreathPhase phase = BreathPhase::Inhale;
    int cycle_index = 1;
    int cycles_total = 5;
    int phase_elapsed_ms = 0;
    int phase_duration_ms = 4000;
    const char* phase_label = "HÍT VÀO";
    const char* phase_hint = "Hít sâu đều qua mũi";
    uint32_t accent_hex = 0x34D399;
    bool phase_just_changed = false;
    bool just_completed = false;
};

struct CustomReminder {
    int id = 0;
    bool enabled = true;
    bool repeat_daily = false;
    bool is_clock_time = false;
    int hour = 0;
    int minute = 0;
    int delay_sec = 0;
    int64_t target_epoch = 0;
    int last_fired_ymd = 0;
    std::string title;
};

struct TickResult {
    bool alert_changed = false;
    bool play_alert_sound = false;
    bool play_phase_sound = false;
    bool play_complete_sound = false;
    bool breathing_changed = false;
    bool breathing_just_finished = false;
    std::string completion_toast;
};

class WellnessManager {
public:
    static WellnessManager& GetInstance() {
        static WellnessManager instance;
        return instance;
    }

    WellnessManager(const WellnessManager&) = delete;
    WellnessManager& operator=(const WellnessManager&) = delete;

    void Initialize() {
        std::lock_guard<std::mutex> lock(mutex_);
        if (initialized_) return;
        initialized_ = true;
        LoadFromNvsLocked();
        ResetBreakCountdownLocked();
        // Stagger daily wellness countdowns so reminders do not collide at once.
        eyes_rem_sec_ = eyes_interval_min_ * 60;
        move_rem_sec_ = move_interval_min_ * 60 + 180;
        water_rem_sec_ = water_interval_min_ * 60 + 360;
        if (break_enabled_) {
            break_rem_sec_ = break_interval_min_ * 60 + 60;
        }
        last_sec_us_ = esp_timer_get_time();
        ESP_LOGI(kTag, "Initialized: break=%s(%dm), water=%dm, move=%dm, eyes=%dm, reminders=%u",
                 break_enabled_ ? "on" : "off", break_interval_min_,
                 water_interval_min_, move_interval_min_, eyes_interval_min_,
                 static_cast<unsigned>(reminders_.size()));
    }

    static bool IsAllowedBreakInterval(int minutes) {
        return minutes == 15 || minutes == 30 || minutes == 45 || minutes == 60;
    }

    static int NearestBreakInterval(int minutes) {
        static constexpr int kAllowed[4] = {15, 30, 45, 60};
        int best = 30;
        int best_diff = 10000;
        for (int v : kAllowed) {
            const int diff = std::abs(minutes - v);
            if (diff < best_diff) {
                best_diff = diff;
                best = v;
            }
        }
        return best;
    }

    bool SetBreakReminder(bool enabled, int interval_minutes) {
        std::lock_guard<std::mutex> lock(mutex_);
        EnsureInitLocked();
        break_enabled_ = enabled;
        if (interval_minutes > 0) {
            break_interval_min_ = NearestBreakInterval(interval_minutes);
        }
        snoozed_ = false;
        focus_after_break_sec_ = -1;
        ResetBreakCountdownLocked();
        if (!break_enabled_ && alert_.active && alert_.kind == AlertKind::Break) {
            alert_ = ActiveAlert{};
            alert_dirty_ = true;
        }
        SaveConfigLocked();
        return true;
    }

    bool SnoozeBreak(int minutes = 5) {
        std::lock_guard<std::mutex> lock(mutex_);
        EnsureInitLocked();
        const int clamped = std::clamp(minutes, 1, 30);
        if (alert_.active && alert_.kind == AlertKind::Break) {
            alert_ = ActiveAlert{};
            alert_dirty_ = true;
        }
        break_enabled_ = true;
        break_rem_sec_ = clamped * 60;
        snoozed_ = true;
        focus_after_break_sec_ = -1;
        return true;
    }

    bool DismissAlert() {
        std::lock_guard<std::mutex> lock(mutex_);
        EnsureInitLocked();
        if (!alert_.active) {
            return false;
        }
        const bool was_break = (alert_.kind == AlertKind::Break);
        alert_ = ActiveAlert{};
        alert_dirty_ = true;
        if (was_break) {
            snoozed_ = false;
            ResetBreakCountdownLocked();
            if (focus_enabled_) {
                focus_after_break_sec_ = 5 * 60;
            }
        }
        return true;
    }

    void StartBreathing(int cycles = 5, bool with_sound = true) {
        std::lock_guard<std::mutex> lock(mutex_);
        EnsureInitLocked();
        breathing_active_ = true;
        breathing_sound_ = with_sound;
        breathing_cycles_total_ = std::clamp(cycles, 5, 10);
        breathing_cycle_idx_ = 1;
        breathing_phase_ = BreathPhase::Inhale;
        breathing_phase_start_us_ = esp_timer_get_time();
        breathing_last_phase_ = BreathPhase::Inhale;
        breathing_phase_announced_ = false;
        // Pause any lower-priority popup while actively breathing.
        if (alert_.active) {
            alert_ = ActiveAlert{};
            alert_dirty_ = true;
        }
    }

    void StopBreathing() {
        std::lock_guard<std::mutex> lock(mutex_);
        if (!breathing_active_) return;
        breathing_active_ = false;
    }

    bool ConfigureDaily(const std::string& type, bool enabled, int interval_minutes,
                        int quiet_start_h = -1, int quiet_end_h = -1) {
        std::lock_guard<std::mutex> lock(mutex_);
        EnsureInitLocked();
        const std::string t = ToLowerAscii(type);
        if (t == "water") {
            water_enabled_ = enabled;
            if (interval_minutes > 0) water_interval_min_ = std::clamp(interval_minutes, 15, 240);
            water_rem_sec_ = water_interval_min_ * 60;
        } else if (t == "move") {
            move_enabled_ = enabled;
            if (interval_minutes > 0) move_interval_min_ = std::clamp(interval_minutes, 15, 240);
            move_rem_sec_ = move_interval_min_ * 60;
        } else if (t == "eyes") {
            eyes_enabled_ = enabled;
            if (interval_minutes > 0) eyes_interval_min_ = std::clamp(interval_minutes, 10, 180);
            eyes_rem_sec_ = eyes_interval_min_ * 60;
        } else if (t == "focus") {
            focus_enabled_ = enabled;
            if (!focus_enabled_) focus_after_break_sec_ = -1;
        } else if (t == "quiet_hours") {
            quiet_enabled_ = enabled;
            if (quiet_start_h >= 0 && quiet_start_h <= 23) quiet_start_hour_ = quiet_start_h;
            if (quiet_end_h >= 0 && quiet_end_h <= 23) quiet_end_hour_ = quiet_end_h;
        } else if (t == "all") {
            water_enabled_ = enabled;
            move_enabled_ = enabled;
            eyes_enabled_ = enabled;
            focus_enabled_ = enabled;
            if (enabled) {
                water_rem_sec_ = water_interval_min_ * 60;
                move_rem_sec_ = move_interval_min_ * 60 + 180;
                eyes_rem_sec_ = eyes_interval_min_ * 60 + 60;
            }
        } else {
            return false;
        }
        SaveConfigLocked();
        return true;
    }

    bool CreateCustomReminder(const std::string& raw_title, int delay_minutes,
                              const std::string& at_time, bool repeat_daily,
                              int* out_id, std::string* out_err) {
        std::lock_guard<std::mutex> lock(mutex_);
        EnsureInitLocked();
        std::string title = SanitizeField(raw_title);
        if (title.empty()) {
            title = "Lời nhắc từ Moji";
        }
        if (title.size() > 72) {
            title.resize(72);
        }

        CustomReminder rem;
        rem.title = title;
        rem.enabled = true;
        rem.repeat_daily = repeat_daily;

        if (!at_time.empty()) {
            int hh = -1;
            int mm = -1;
            if (!ParseHhMm(at_time, &hh, &mm)) {
                if (out_err) *out_err = "Invalid at_time format. Use HH:MM (00:00-23:59).";
                return false;
            }
            rem.is_clock_time = true;
            rem.hour = hh;
            rem.minute = mm;
            const std::time_t now = std::time(nullptr);
            if (now >= 1700000000) {
                std::tm local{};
                localtime_r(&now, &local);
                const int now_min = local.tm_hour * 60 + local.tm_min;
                const int target_min = hh * 60 + mm;
                if (target_min == now_min) {
                    rem.last_fired_ymd = (local.tm_year + 1900) * 10000 +
                                         (local.tm_mon + 1) * 100 + local.tm_mday;
                }
            }
        } else if (delay_minutes > 0) {
            rem.is_clock_time = false;
            rem.delay_sec = std::clamp(delay_minutes, 1, 1440) * 60;
            const std::time_t now = std::time(nullptr);
            if (now >= 1700000000) {
                rem.target_epoch = static_cast<int64_t>(now) + rem.delay_sec;
            }
        } else {
            if (out_err) *out_err = "Provide delay_minutes (>0) or at_time (HH:MM).";
            return false;
        }

        if (reminders_.size() >= kMaxCustomReminders) {
            // Evict the oldest disabled or first entry to stay within NVS cap.
            auto it = std::find_if(reminders_.begin(), reminders_.end(),
                                   [](const CustomReminder& r) { return !r.enabled; });
            if (it != reminders_.end()) {
                reminders_.erase(it);
            } else {
                reminders_.erase(reminders_.begin());
            }
        }

        rem.id = next_reminder_id_++;
        if (next_reminder_id_ > 9999) next_reminder_id_ = 1;
        reminders_.push_back(rem);
        SaveConfigLocked();
        SaveRemindersLocked();
        if (out_id) *out_id = rem.id;
        return true;
    }

    bool DeleteCustomReminder(int id) {
        std::lock_guard<std::mutex> lock(mutex_);
        EnsureInitLocked();
        const auto prev = reminders_.size();
        reminders_.erase(
            std::remove_if(reminders_.begin(), reminders_.end(),
                           [id](const CustomReminder& r) { return r.id == id; }),
            reminders_.end());
        if (reminders_.size() == prev) {
            return false;
        }
        SaveRemindersLocked();
        return true;
    }

    void ClearAllCustomReminders() {
        std::lock_guard<std::mutex> lock(mutex_);
        EnsureInitLocked();
        reminders_.clear();
        SaveRemindersLocked();
    }

    std::string BuildStatusSummary() const {
        std::lock_guard<std::mutex> lock(mutex_);
        char buf[384];
        std::string out;
        std::snprintf(buf, sizeof(buf),
                      "Break: %s (%dm, left %dm%02ds%s)\n"
                      "Daily: water=%s(%dm), move=%s(%dm), eyes=%s(%dm), focus=%s\n"
                      "Quiet: %s (%02d:00-%02d:00)\n",
                      break_enabled_ ? "on" : "off", break_interval_min_,
                      std::max(0, break_rem_sec_ / 60), std::max(0, break_rem_sec_ % 60),
                      snoozed_ ? ", snoozed" : "",
                      water_enabled_ ? "on" : "off", water_interval_min_,
                      move_enabled_ ? "on" : "off", move_interval_min_,
                      eyes_enabled_ ? "on" : "off", eyes_interval_min_,
                      focus_enabled_ ? "on" : "off",
                      quiet_enabled_ ? "on" : "off", quiet_start_hour_, quiet_end_hour_);
        out = buf;
        if (reminders_.empty()) {
            out += "Custom reminders: none";
        } else {
            out += "Custom reminders:\n";
            for (const auto& r : reminders_) {
                if (r.is_clock_time) {
                    std::snprintf(buf, sizeof(buf), "#%d [%02d:%02d%s] ",
                                  r.id, r.hour, r.minute,
                                  r.repeat_daily ? " daily" : "");
                } else {
                    std::snprintf(buf, sizeof(buf), "#%d [in %dm] ",
                                  r.id, std::max(1, (r.delay_sec + 59) / 60));
                }
                out += buf;
                out += r.title;
                out += "\n";
            }
        }
        return out;
    }

    TickResult Tick() {
        std::lock_guard<std::mutex> lock(mutex_);
        EnsureInitLocked();
        TickResult res;
        if (alert_dirty_) {
            res.alert_changed = true;
            alert_dirty_ = false;
        }

        const int64_t now_us = esp_timer_get_time();

        // 1. Breathing Coach sub-second progression (4-4-6-2)
        if (breathing_active_) {
            res.breathing_changed = true;
            UpdateBreathingLocked(now_us, &res);
        }

        // 2. 1-second wall/countdown step
        const int elapsed_sec = static_cast<int>((now_us - last_sec_us_) / 1000000LL);
        if (elapsed_sec >= 1) {
            last_sec_us_ += static_cast<int64_t>(elapsed_sec) * 1000000LL;
            if ((now_us - last_sec_us_) > 5000000LL) {
                last_sec_us_ = now_us;
            }
            StepOneSecondLocked(std::min(elapsed_sec, 10), &res);
        }

        return res;
    }

    ActiveAlert GetActiveAlert() const {
        std::lock_guard<std::mutex> lock(mutex_);
        return alert_;
    }

    BreathingSnapshot GetBreathingSnapshot() const {
        std::lock_guard<std::mutex> lock(mutex_);
        BreathingSnapshot s;
        s.active = breathing_active_;
        if (!breathing_active_) return s;
        const int64_t now_us = esp_timer_get_time();
        s.phase = breathing_phase_;
        s.cycle_index = breathing_cycle_idx_;
        s.cycles_total = breathing_cycles_total_;
        s.phase_duration_ms = PhaseDurationMs(breathing_phase_);
        s.phase_elapsed_ms = std::clamp(
            static_cast<int>((now_us - breathing_phase_start_us_) / 1000LL),
            0, s.phase_duration_ms);
        switch (breathing_phase_) {
            case BreathPhase::Inhale:
                s.phase_label = "HÍT VÀO";
                s.phase_hint = "Hít sâu chậm qua mũi";
                s.accent_hex = 0x34D399;
                break;
            case BreathPhase::Hold:
                s.phase_label = "GIỮ HƠI";
                s.phase_hint = "Thả lỏng vai, giữ nhịp";
                s.accent_hex = 0xFBBF24;
                break;
            case BreathPhase::Exhale:
                s.phase_label = "THỞ RA";
                s.phase_hint = "Thở ra chậm đều qua miệng";
                s.accent_hex = 0x38BDF8;
                break;
            case BreathPhase::Rest:
                s.phase_label = "NGHỈ NHẸ";
                s.phase_hint = "Thư giãn trước chu kỳ mới";
                s.accent_hex = 0xA78BFA;
                break;
        }
        return s;
    }

    bool FormatBreakChip(char* buf, size_t size) const {
        std::lock_guard<std::mutex> lock(mutex_);
        if (!break_enabled_ || breathing_active_ || alert_.active) {
            if (size > 0) buf[0] = '\0';
            return false;
        }
        const int mins = std::max(1, (break_rem_sec_ + 59) / 60);
        std::snprintf(buf, size, snoozed_ ? "Hoãn %dp" : "Nghỉ %dp", mins);
        return true;
    }

private:
    WellnessManager() = default;
    ~WellnessManager() = default;

    void EnsureInitLocked() {
        if (!initialized_) {
            initialized_ = true;
            LoadFromNvsLocked();
            ResetBreakCountdownLocked();
            last_sec_us_ = esp_timer_get_time();
        }
    }

    static int PhaseDurationMs(BreathPhase p) {
        switch (p) {
            case BreathPhase::Inhale: return 4000;
            case BreathPhase::Hold: return 4000;
            case BreathPhase::Exhale: return 6000;
            case BreathPhase::Rest: return 2000;
        }
        return 4000;
    }

    static BreathPhase NextPhase(BreathPhase p) {
        switch (p) {
            case BreathPhase::Inhale: return BreathPhase::Hold;
            case BreathPhase::Hold: return BreathPhase::Exhale;
            case BreathPhase::Exhale: return BreathPhase::Rest;
            case BreathPhase::Rest: return BreathPhase::Inhale;
        }
        return BreathPhase::Inhale;
    }

    void UpdateBreathingLocked(int64_t now_us, TickResult* res) {
        const int dur_ms = PhaseDurationMs(breathing_phase_);
        const int elapsed_ms = static_cast<int>((now_us - breathing_phase_start_us_) / 1000LL);
        if (!breathing_phase_announced_) {
            breathing_phase_announced_ = true;
            if (breathing_sound_) res->play_phase_sound = true;
        }
        if (elapsed_ms < dur_ms) {
            return;
        }

        const BreathPhase next = NextPhase(breathing_phase_);
        if (next == BreathPhase::Inhale) {
            if (breathing_cycle_idx_ >= breathing_cycles_total_) {
                breathing_active_ = false;
                res->breathing_just_finished = true;
                if (breathing_sound_) res->play_complete_sound = true;
                char msg[96];
                std::snprintf(msg, sizeof(msg), "Hoàn thành %d chu kỳ thở 4-4-6-2!",
                              breathing_cycles_total_);
                res->completion_toast = msg;
                return;
            }
            ++breathing_cycle_idx_;
        }
        breathing_phase_ = next;
        breathing_phase_start_us_ = now_us;
        if (breathing_sound_) {
            res->play_phase_sound = true;
        }
    }

    bool IsQuietHourLocked(std::time_t now, const std::tm* local_opt) const {
        if (!quiet_enabled_ || now < 1700000000 || local_opt == nullptr) {
            return false;
        }
        const int h = local_opt->tm_hour;
        if (quiet_start_hour_ == quiet_end_hour_) {
            return false;
        }
        if (quiet_start_hour_ > quiet_end_hour_) {
            return (h >= quiet_start_hour_ || h < quiet_end_hour_);
        }
        return (h >= quiet_start_hour_ && h < quiet_end_hour_);
    }

    void TriggerAlertLocked(AlertKind kind, const char* tag, const std::string& title,
                            const std::string& body, const char* hint,
                            uint32_t accent_hex, int show_sec, TickResult* res) {
        if (breathing_active_) {
            return;
        }
        alert_.active = true;
        alert_.kind = kind;
        alert_.tag = tag;
        alert_.title = title;
        alert_.body = body;
        alert_.hint = hint;
        alert_.accent_hex = accent_hex;
        alert_.remaining_show_sec = show_sec;
        res->alert_changed = true;
        res->play_alert_sound = true;
    }

    void ResetBreakCountdownLocked() {
        break_rem_sec_ = break_interval_min_ * 60;
    }

    void StepOneSecondLocked(int step_sec, TickResult* res) {
        if (alert_.active) {
            alert_.remaining_show_sec -= step_sec;
            if (alert_.remaining_show_sec <= 0) {
                const bool was_break = (alert_.kind == AlertKind::Break);
                alert_ = ActiveAlert{};
                res->alert_changed = true;
                if (was_break) {
                    snoozed_ = false;
                    ResetBreakCountdownLocked();
                    if (focus_enabled_) {
                        focus_after_break_sec_ = 5 * 60;
                    }
                }
            }
        }

        const std::time_t now = std::time(nullptr);
        std::tm local{};
        bool has_time = false;
        int ymd = 0;
        if (now >= 1700000000) {
            localtime_r(&now, &local);
            has_time = true;
            ymd = (local.tm_year + 1900) * 10000 + (local.tm_mon + 1) * 100 + local.tm_mday;
        }
        const bool quiet = IsQuietHourLocked(now, has_time ? &local : nullptr);

        // 1. Custom Voice Reminders (always evaluated, even during quiet hours)
        bool reminders_modified = false;
        for (size_t i = 0; i < reminders_.size();) {
            auto& r = reminders_[i];
            if (!r.enabled) {
                ++i;
                continue;
            }
            bool fire = false;
            if (r.is_clock_time) {
                if (has_time && local.tm_hour == r.hour && local.tm_min == r.minute &&
                    r.last_fired_ymd != ymd) {
                    if (r.target_epoch <= 0 || static_cast<int64_t>(now) >= r.target_epoch - 60) {
                        fire = true;
                        r.last_fired_ymd = ymd;
                        r.target_epoch = 0;
                        reminders_modified = true;
                    }
                }
            } else {
                if (has_time && r.target_epoch > 0) {
                    if (static_cast<int64_t>(now) >= r.target_epoch) {
                        fire = true;
                    }
                } else {
                    r.delay_sec -= step_sec;
                    if (r.delay_sec <= 0) {
                        fire = true;
                    }
                }
            }

            if (fire && !breathing_active_) {
                char time_note[48];
                if (has_time) {
                    std::snprintf(time_note, sizeof(time_note), "Lúc %02d:%02d · Giờ VN",
                                  local.tm_hour, local.tm_min);
                } else {
                    std::snprintf(time_note, sizeof(time_note), "Lời nhắc bằng giọng nói");
                }
                TriggerAlertLocked(AlertKind::Custom, "LỜI NHẮC", r.title, time_note,
                                   "Nhấn BOOT để đóng", 0xFBBF24, 60, res);
                if (!r.repeat_daily) {
                    reminders_.erase(reminders_.begin() + static_cast<ptrdiff_t>(i));
                    reminders_modified = true;
                    continue;
                }
            }
            ++i;
        }
        if (reminders_modified) {
            SaveRemindersLocked();
        }

        if (quiet || breathing_active_) {
            return;
        }

        // 2. Focus after break countdown
        if (focus_enabled_ && focus_after_break_sec_ > 0) {
            focus_after_break_sec_ -= step_sec;
            if (focus_after_break_sec_ <= 0) {
                focus_after_break_sec_ = -1;
                if (!alert_.active) {
                    TriggerAlertLocked(AlertKind::Focus, "TẬP TRUNG",
                                       "Quay lại làm việc",
                                       "Hết 5 phút nghỉ ngơi · Bắt đầu nhịp mới!",
                                       "Nhấn BOOT để đóng", 0x34D399, 45, res);
                }
            }
        }

        // 3. Smart Break Reminder
        if (break_enabled_) {
            break_rem_sec_ -= step_sec;
            if (break_rem_sec_ <= 0) {
                if (!alert_.active) {
                    char msg[96];
                    std::snprintf(msg, sizeof(msg),
                                  "Bạn đã làm việc %d phút · Hãy thư giãn 5 phút!",
                                  snoozed_ ? 5 : break_interval_min_);
                    snoozed_ = false;
                    ResetBreakCountdownLocked();
                    TriggerAlertLocked(AlertKind::Break, "NGHỈ NGƠI",
                                       "Đến giờ nghỉ giải lao", msg,
                                       "BOOT: Hoãn 5p · Giữ/2x: Bỏ qua", 0xF97316, 120, res);
                } else {
                    break_rem_sec_ = 30;
                }
            }
        }

        // 4. Daily Wellness Reminders (Water, Move, Eyes, Fixed Focus slots)
        if (eyes_enabled_) {
            eyes_rem_sec_ -= step_sec;
            if (eyes_rem_sec_ <= 0) {
                eyes_rem_sec_ = eyes_interval_min_ * 60;
                if (!alert_.active) {
                    TriggerAlertLocked(AlertKind::Eyes, "THƯ GIÃN MẮT",
                                       "Nhìn xa 20 giây",
                                       "Quy tắc 20-20-20 · Chớp mắt đều giảm mỏi",
                                       "Nhấn BOOT để đóng", 0x38BDF8, 45, res);
                }
            }
        }

        if (move_enabled_) {
            move_rem_sec_ -= step_sec;
            if (move_rem_sec_ <= 0) {
                move_rem_sec_ = move_interval_min_ * 60;
                if (!alert_.active) {
                    TriggerAlertLocked(AlertKind::Move, "VẬN ĐỘNG",
                                       "Đứng dậy vươn vai",
                                       "Đi lại 1–2 phút và xoay nhẹ cổ vai gáy",
                                       "Nhấn BOOT để đóng", 0xA78BFA, 45, res);
                }
            }
        }

        if (water_enabled_) {
            water_rem_sec_ -= step_sec;
            if (water_rem_sec_ <= 0) {
                water_rem_sec_ = water_interval_min_ * 60;
                if (!alert_.active) {
                    TriggerAlertLocked(AlertKind::Water, "UỐNG NƯỚC",
                                       "Bổ sung nước ngay",
                                       "Uống 1 ngụm nước lọc giúp tỉnh táo hơn",
                                       "Nhấn BOOT để đóng", 0x06B6D4, 45, res);
                }
            }
        }

        if (focus_enabled_ && has_time && local.tm_min == 30 &&
            (local.tm_hour == 8 || local.tm_hour == 13)) {
            const int slot_key = ymd * 100 + local.tm_hour;
            if (last_daily_focus_slot_ != slot_key && !alert_.active) {
                last_daily_focus_slot_ = slot_key;
                TriggerAlertLocked(AlertKind::Focus, "TẬP TRUNG",
                                   "Bắt đầu phiên tập trung",
                                   local.tm_hour < 12 ? "Chào buổi sáng · Làm việc hiệu quả!"
                                                      : "Vào ca chiều · Giữ nhịp tập trung!",
                                   "Nhấn BOOT để đóng", 0x34D399, 45, res);
            }
        }
    }

    static std::string ToLowerAscii(std::string s) {
        for (char& ch : s) {
            const unsigned char c = static_cast<unsigned char>(ch);
            if (c >= 'A' && c <= 'Z') ch = static_cast<char>(c - 'A' + 'a');
        }
        return s;
    }

    static std::string SanitizeField(std::string s) {
        for (char& ch : s) {
            if (ch == '|' || ch == '\n' || ch == '\r') ch = ' ';
        }
        return s;
    }

    static bool ParseHhMm(const std::string& s, int* hh, int* mm) {
        int h = -1;
        int m = -1;
        if (std::sscanf(s.c_str(), "%d:%d", &h, &m) == 2 &&
            h >= 0 && h <= 23 && m >= 0 && m <= 59) {
            *hh = h;
            *mm = m;
            return true;
        }
        return false;
    }

    void LoadFromNvsLocked() {
        Settings settings(kNvsNs, false);
        const std::string cfg = settings.GetString("cfg", "");
        if (!cfg.empty()) {
            int b_en = 1, b_min = 30, w_en = 1, w_min = 90;
            int m_en = 1, m_min = 60, e_en = 1, e_min = 30;
            int f_en = 1, q_en = 1, q_s = 22, q_e = 7, next_id = 1;
            if (std::sscanf(cfg.c_str(), "%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d",
                            &b_en, &b_min, &w_en, &w_min, &m_en, &m_min,
                            &e_en, &e_min, &f_en, &q_en, &q_s, &q_e, &next_id) == 13) {
                break_enabled_ = (b_en != 0);
                break_interval_min_ = NearestBreakInterval(b_min);
                water_enabled_ = (w_en != 0);
                water_interval_min_ = std::clamp(w_min, 15, 240);
                move_enabled_ = (m_en != 0);
                move_interval_min_ = std::clamp(m_min, 15, 240);
                eyes_enabled_ = (e_en != 0);
                eyes_interval_min_ = std::clamp(e_min, 10, 180);
                focus_enabled_ = (f_en != 0);
                quiet_enabled_ = (q_en != 0);
                quiet_start_hour_ = std::clamp(q_s, 0, 23);
                quiet_end_hour_ = std::clamp(q_e, 0, 23);
                next_reminder_id_ = std::clamp(next_id, 1, 9999);
            }
        }

        reminders_.clear();
        char key[16];
        for (size_t i = 0; i < kMaxCustomReminders; ++i) {
            std::snprintf(key, sizeof(key), "rem_%u", static_cast<unsigned>(i));
            const std::string raw = settings.GetString(key, "");
            if (raw.empty()) continue;
            CustomReminder r;
            int id = 0, en = 1, rep = 0, clk = 0, hh = 0, mm = 0, dly = 0, ymd = 0;
            long long ep = 0;
            int consumed = 0;
            if (std::sscanf(raw.c_str(), "%d|%d|%d|%d|%d|%d|%d|%lld|%d|%n",
                            &id, &en, &rep, &clk, &hh, &mm, &dly, &ep, &ymd, &consumed) >= 9 &&
                consumed > 0 && static_cast<size_t>(consumed) <= raw.size()) {
                r.id = id;
                r.enabled = (en != 0);
                r.repeat_daily = (rep != 0);
                r.is_clock_time = (clk != 0);
                r.hour = std::clamp(hh, 0, 23);
                r.minute = std::clamp(mm, 0, 59);
                r.delay_sec = std::max(0, dly);
                r.target_epoch = static_cast<int64_t>(ep);
                r.last_fired_ymd = ymd;
                r.title = raw.substr(static_cast<size_t>(consumed));
                reminders_.push_back(std::move(r));
            }
        }
    }

    void SaveConfigLocked() const {
        Settings settings(kNvsNs, true);
        char buf[128];
        std::snprintf(buf, sizeof(buf), "%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d",
                      break_enabled_ ? 1 : 0, break_interval_min_,
                      water_enabled_ ? 1 : 0, water_interval_min_,
                      move_enabled_ ? 1 : 0, move_interval_min_,
                      eyes_enabled_ ? 1 : 0, eyes_interval_min_,
                      focus_enabled_ ? 1 : 0, quiet_enabled_ ? 1 : 0,
                      quiet_start_hour_, quiet_end_hour_, next_reminder_id_);
        settings.SetString("cfg", buf);
    }

    void SaveRemindersLocked() const {
        Settings settings(kNvsNs, true);
        char key[16];
        char prefix[128];
        for (size_t i = 0; i < kMaxCustomReminders; ++i) {
            std::snprintf(key, sizeof(key), "rem_%u", static_cast<unsigned>(i));
            if (i < reminders_.size()) {
                const auto& r = reminders_[i];
                std::snprintf(prefix, sizeof(prefix), "%d|%d|%d|%d|%d|%d|%d|%lld|%d|",
                              r.id, r.enabled ? 1 : 0, r.repeat_daily ? 1 : 0,
                              r.is_clock_time ? 1 : 0, r.hour, r.minute,
                              r.delay_sec, static_cast<long long>(r.target_epoch),
                              r.last_fired_ymd);
                settings.SetString(key, std::string(prefix) + r.title);
            } else {
                settings.SetString(key, "");
            }
        }
    }

    mutable std::mutex mutex_;
    bool initialized_ = false;
    int64_t last_sec_us_ = 0;

    // Smart Break
    bool break_enabled_ = true;
    int break_interval_min_ = 30;
    int break_rem_sec_ = 1800;
    bool snoozed_ = false;

    // Daily Wellness
    bool water_enabled_ = true;
    int water_interval_min_ = 90;
    int water_rem_sec_ = 5400;

    bool move_enabled_ = true;
    int move_interval_min_ = 60;
    int move_rem_sec_ = 3600;

    bool eyes_enabled_ = true;
    int eyes_interval_min_ = 30;
    int eyes_rem_sec_ = 1800;

    bool focus_enabled_ = true;
    int focus_after_break_sec_ = -1;
    int last_daily_focus_slot_ = 0;

    bool quiet_enabled_ = true;
    int quiet_start_hour_ = 22;
    int quiet_end_hour_ = 7;

    // Breathing Coach
    bool breathing_active_ = false;
    bool breathing_sound_ = true;
    int breathing_cycles_total_ = 5;
    int breathing_cycle_idx_ = 1;
    BreathPhase breathing_phase_ = BreathPhase::Inhale;
    BreathPhase breathing_last_phase_ = BreathPhase::Inhale;
    int64_t breathing_phase_start_us_ = 0;
    bool breathing_phase_announced_ = false;

    // Active Alert Banner
    ActiveAlert alert_{};
    bool alert_dirty_ = false;

    // Custom Voice Reminders
    int next_reminder_id_ = 1;
    std::vector<CustomReminder> reminders_;
};

}  // namespace moji_wellness
