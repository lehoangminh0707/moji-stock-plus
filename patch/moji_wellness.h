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
#include <deque>
#include <mutex>
#include <string>
#include <vector>

namespace moji_wellness {

inline constexpr const char* kTag = "MojiWellness";
inline constexpr const char* kNvsNs = "moji_well";
inline constexpr size_t kMaxCustomReminders = 10;
inline constexpr size_t kMaxPendingAlerts = 16;

enum class AlertKind { None, Break, Water, Move, Eyes, Focus, Breathing, Custom };
enum class BreathPhase { Inhale, Hold, Exhale, Rest };

struct BreathingPattern {
    const char* name;
    uint16_t inhale_seconds;
    uint16_t hold_after_inhale;
    uint16_t exhale_seconds;
    uint16_t hold_after_exhale;
    uint8_t cycles;

    bool IsTwoPhase() const {
        return hold_after_inhale == 0 && hold_after_exhale == 0;
    }
    bool IsFourPhase() const {
        return hold_after_inhale > 0 && hold_after_exhale > 0;
    }
};

struct BreathingPreset {
    const char* key;
    const char* group;
    bool advanced;
    BreathingPattern pattern;
};

inline constexpr BreathingPreset kBreathingPresets[] = {
    // Nhóm A – Thở 2 thì (Beginner)
    {"4-4", "Nhóm A · Thở 2 thì (Beginner)", false, {"4-4 Cân bằng", 4, 0, 4, 0, 5}},
    {"4-6", "Nhóm A · Thở 2 thì (Beginner)", false, {"4-6 Thở ra dài", 4, 0, 6, 0, 5}},
    {"4-8", "Nhóm A · Thở 2 thì (Beginner)", false, {"4-8 Thở ra dài hơn", 4, 0, 8, 0, 5}},
    {"5-5", "Nhóm A · Thở 2 thì (Beginner)", false, {"5-5 Nhịp đều", 5, 0, 5, 0, 5}},
    // Nhóm B – Thở 4 thì (Intermediate)
    {"4-4-4-4", "Nhóm B · Thở 4 thì (Intermediate)", false, {"4-4-4-4 Box Breathing", 4, 4, 4, 4, 5}},
    {"4-4-6-2", "Nhóm B · Thở 4 thì (Intermediate)", false, {"4-4-6-2 Moji Signature", 4, 4, 6, 2, 8}},
    {"4-2-6-2", "Nhóm B · Thở 4 thì (Intermediate)", false, {"4-2-6-2 Giữ hơi ngắn", 4, 2, 6, 2, 5}},
    // Nhóm Nâng cao (chỉ mở khi người dùng chủ động chọn)
    {"4-7-8", "Nâng cao (chọn chủ động)", true, {"4-7-8 Thư giãn sâu", 4, 7, 8, 0, 4}},
    {"6-2-8-2", "Nâng cao (chọn chủ động)", true, {"6-2-8-2 Thiền sâu", 6, 2, 8, 2, 5}},
    {"6-6-6-6", "Nâng cao (chọn chủ động)", true, {"6-6-6-6 Box Nâng cao", 6, 6, 6, 6, 5}},
    // Yoga / Pranayama: cues are displayed phase-by-phase; no forced breath holds.
    {"nadi-shodhana", "Yoga · Pranayama", false, {"Nadi Shodhana · Thở luân phiên", 4, 0, 4, 0, 6}},
    {"ujjayi", "Yoga · Pranayama", false, {"Ujjayi · Thở đại dương", 4, 0, 6, 0, 6}},
    {"bhramari", "Yoga · Pranayama", false, {"Bhramari · Thở tiếng ong", 4, 0, 6, 0, 6}},
    {"dirga", "Yoga · Pranayama", false, {"Dirga · Thở ba phần", 4, 0, 6, 0, 6}},
};

struct ActiveAlert {
    bool active = false;
    AlertKind kind = AlertKind::None;
    std::string tag;
    std::string title;
    std::string body;
    std::string hint;
    uint32_t accent_hex = 0x38BDF8;
    int remaining_show_sec = 0;
    int source_id = 0;
};

struct BreathingSnapshot {
    bool active = false;
    BreathPhase phase = BreathPhase::Inhale;
    int cycle_index = 1;
    int cycles_total = 8;
    int phase_elapsed_ms = 0;
    int phase_duration_ms = 4000;
    const char* phase_label = "HÍT VÀO";
    const char* phase_hint = "Hít sâu chậm qua mũi";
    const char* mode_label = "Thở 4 thì";
    std::string pattern_name = "4-4-6-2 Moji Signature";
    std::string ratio_text = "4-4-6-2";
    bool is_two_phase = false;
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
    bool pending = false;
    int pending_ymd = 0;
    std::string title;
};

struct TickResult {
    bool alert_changed = false;
    bool play_alert_sound = false;
    bool play_phase_sound = false;
    bool play_complete_sound = false;
    bool breathing_changed = false;
    bool breathing_just_finished = false;
    std::string alert_toast;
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
            break_rem_sec_ = break_interval_min_ * 60;
        }
        last_sec_us_ = esp_timer_get_time();
        ESP_LOGI(kTag, "Initialized: break=%s(%dm), water=%dm, move=%dm, eyes=%dm, reminders=%u",
                 break_enabled_ ? "on" : "off", break_interval_min_,
                 water_interval_min_, move_interval_min_, eyes_interval_min_,
                 static_cast<unsigned>(reminders_.size()));
    }

    static int NormalizeBreakInterval(int minutes) {
        if (minutes <= 0) return 30;
        return std::clamp(minutes, 1, 120);
    }

    bool SetBreakReminder(bool enabled, int interval_minutes) {
        std::lock_guard<std::mutex> lock(mutex_);
        EnsureInitLocked();
        break_enabled_ = enabled;
        if (interval_minutes > 0) {
            break_interval_min_ = NormalizeBreakInterval(interval_minutes);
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
        const int completed_custom_id =
            (alert_.kind == AlertKind::Custom) ? alert_.source_id : 0;
        alert_ = ActiveAlert{};
        alert_dirty_ = true;
        if (completed_custom_id > 0) {
            FinalizeCustomReminderLocked(completed_custom_id);
        }
        if (was_break) {
            snoozed_ = false;
            ResetBreakCountdownLocked();
            if (focus_enabled_ && !pomodoro_mode_active_) {
                focus_after_break_sec_ = 5 * 60;
            }
        }
        return true;
    }

    // Pomodoro owns work/break timing while active. Keep the legacy Smart Break
    // configuration intact, but suspend its countdown and queued break popup.
    void SetPomodoroMode(bool active) {
        std::lock_guard<std::mutex> lock(mutex_);
        EnsureInitLocked();
        if (pomodoro_mode_active_ == active) return;
        pomodoro_mode_active_ = active;
        if (active) {
            focus_after_break_sec_ = -1;
            pending_alerts_.erase(
                std::remove_if(pending_alerts_.begin(), pending_alerts_.end(),
                               [](const ActiveAlert& a) { return a.kind == AlertKind::Break; }),
                pending_alerts_.end());
            if (alert_.active && alert_.kind == AlertKind::Break) {
                alert_ = ActiveAlert{};
                alert_dirty_ = true;
            }
        } else {
            ResetBreakCountdownLocked();
            focus_after_break_sec_ = -1;
        }
    }

    bool IsPomodoroMode() const {
        std::lock_guard<std::mutex> lock(mutex_);
        return pomodoro_mode_active_;
    }

    static std::string FormatRatio(const BreathingPattern& p) {
        char buf[32];
        if (p.IsTwoPhase()) {
            std::snprintf(buf, sizeof(buf), "%u-%u",
                          static_cast<unsigned>(p.inhale_seconds),
                          static_cast<unsigned>(p.exhale_seconds));
        } else if (p.hold_after_exhale == 0) {
            std::snprintf(buf, sizeof(buf), "%u-%u-%u",
                          static_cast<unsigned>(p.inhale_seconds),
                          static_cast<unsigned>(p.hold_after_inhale),
                          static_cast<unsigned>(p.exhale_seconds));
        } else {
            std::snprintf(buf, sizeof(buf), "%u-%u-%u-%u",
                          static_cast<unsigned>(p.inhale_seconds),
                          static_cast<unsigned>(p.hold_after_inhale),
                          static_cast<unsigned>(p.exhale_seconds),
                          static_cast<unsigned>(p.hold_after_exhale));
        }
        return std::string(buf);
    }

    static BreathingPattern SanitizePattern(const BreathingPattern& raw, const std::string& fallback_name,
                                            std::string* stored_name) {
        BreathingPattern clean{};
        clean.inhale_seconds = static_cast<uint16_t>(std::clamp<int>(raw.inhale_seconds, 1, 30));
        clean.hold_after_inhale = static_cast<uint16_t>(std::clamp<int>(raw.hold_after_inhale, 0, 30));
        clean.exhale_seconds = static_cast<uint16_t>(std::clamp<int>(raw.exhale_seconds, 1, 30));
        clean.hold_after_exhale = static_cast<uint16_t>(std::clamp<int>(raw.hold_after_exhale, 0, 30));
        clean.cycles = static_cast<uint8_t>(std::clamp<int>(raw.cycles, 1, 20));
        if (stored_name != nullptr) {
            std::string nm = (raw.name != nullptr && raw.name[0] != '\0') ? SanitizeField(raw.name) : fallback_name;
            if (nm.empty()) {
                nm = FormatRatio(clean);
            }
            if (nm.size() > 40) {
                nm.resize(40);
            }
            *stored_name = std::move(nm);
            clean.name = stored_name->c_str();
        } else {
            clean.name = (raw.name != nullptr) ? raw.name : "";
        }
        return clean;
    }

    static const BreathingPreset* FindPresetByKeyLocked(const std::string& raw_key) {
        std::string norm;
        for (char ch : raw_key) {
            const unsigned char c = static_cast<unsigned char>(ch);
            if (c >= 'A' && c <= 'Z') {
                norm += static_cast<char>(c - 'A' + 'a');
            } else if (ch == ':' || ch == '/' || ch == ' ' || ch == '_') {
                if (norm.empty() || norm.back() != '-') norm += '-';
            } else {
                norm += ch;
            }
        }
        while (!norm.empty() && norm.front() == '-') norm.erase(norm.begin());
        while (!norm.empty() && norm.back() == '-') norm.pop_back();
        if (norm.empty() || norm == "default" || norm == "moji" || norm == "signature" || norm == "moji-signature") {
            return &kBreathingPresets[5];  // 4-4-6-2 Moji Signature
        }
        if (norm == "balance" || norm == "can-bang") return &kBreathingPresets[0];
        if (norm == "long-exhale" || norm == "tho-ra-dai") return &kBreathingPresets[1];
        if (norm == "deep-exhale" || norm == "tho-ra-dai-hon") return &kBreathingPresets[2];
        if (norm == "even" || norm == "nhip-deu") return &kBreathingPresets[3];
        if (norm == "box" || norm == "box-breathing") return &kBreathingPresets[4];
        if (norm == "short-hold" || norm == "giu-hoi-ngan") return &kBreathingPresets[6];
        for (const auto& preset : kBreathingPresets) {
            if (norm == preset.key) {
                return &preset;
            }
        }
        return nullptr;
    }

    static bool ParseRatioString(const std::string& raw, BreathingPattern* out) {
        int nums[4] = {0, 0, 0, 0};
        int count = 0;
        int cur = -1;
        for (char ch : raw) {
            if (ch >= '0' && ch <= '9') {
                cur = (cur < 0) ? (ch - '0') : (cur * 10 + (ch - '0'));
                if (cur > 60) cur = 60;
            } else if (ch == '-' || ch == ':' || ch == '/' || ch == ' ' || ch == ',') {
                if (cur >= 0) {
                    if (count >= 4) return false;
                    nums[count++] = cur;
                    cur = -1;
                }
            } else {
                return false;
            }
        }
        if (cur >= 0) {
            if (count >= 4) return false;
            nums[count++] = cur;
        }
        if (count == 2) {
            *out = BreathingPattern{"Thở 2 thì tùy chỉnh",
                                    static_cast<uint16_t>(nums[0]), 0,
                                    static_cast<uint16_t>(nums[1]), 0, 5};
            return nums[0] > 0 && nums[1] > 0;
        }
        if (count == 3) {
            *out = BreathingPattern{"Thở tùy chỉnh",
                                    static_cast<uint16_t>(nums[0]), static_cast<uint16_t>(nums[1]),
                                    static_cast<uint16_t>(nums[2]), 0, 5};
            return nums[0] > 0 && nums[2] > 0;
        }
        if (count == 4) {
            *out = BreathingPattern{"Thở 4 thì tùy chỉnh",
                                    static_cast<uint16_t>(nums[0]), static_cast<uint16_t>(nums[1]),
                                    static_cast<uint16_t>(nums[2]), static_cast<uint16_t>(nums[3]), 5};
            return nums[0] > 0 && nums[2] > 0;
        }
        return false;
    }

    std::string ListBreathingPresets(bool include_advanced) const {
        std::string out;
        const char* cur_group = "";
        for (const auto& p : kBreathingPresets) {
            if (p.advanced && !include_advanced) continue;
            if (std::strcmp(cur_group, p.group) != 0) {
                if (!out.empty()) out += "\n";
                out += p.group;
                out += ":\n";
                cur_group = p.group;
            }
            const std::string ratio = FormatRatio(p.pattern);
            char line[144];
            std::snprintf(line, sizeof(line), "- %s (%s, mặc định %u chu kỳ)\n",
                          p.pattern.name, ratio.c_str(),
                          static_cast<unsigned>(p.pattern.cycles));
            out += line;
        }
        if (!include_advanced) {
            out += "Các tỷ lệ nâng cao (4-7-8, 6-2-8-2, 6-6-6-6 và tỷ lệ tự cấu hình) chỉ mở khi bạn chủ động chọn.";
        }
        return out;
    }

    void StartBreathingPattern(const BreathingPattern& pattern, bool with_sound = true,
                               bool save_preference = true) {
        std::lock_guard<std::mutex> lock(mutex_);
        EnsureInitLocked();
        StartBreathingPatternLocked(pattern, with_sound, save_preference);
    }

    void StartBreathing(int cycles = 0, bool with_sound = true) {
        std::lock_guard<std::mutex> lock(mutex_);
        EnsureInitLocked();
        BreathingPattern pat = active_pattern_;
        const std::string name_copy = active_pattern_name_;
        pat.name = name_copy.c_str();
        if (cycles > 0) {
            pat.cycles = static_cast<uint8_t>(std::clamp(cycles, 1, 20));
        }
        StartBreathingPatternLocked(pat, with_sound, cycles > 0);
    }

    bool StartBreathingFromRequest(const std::string& pattern_key, int cycles_override,
                                   int inhale_s, int hold_inhale_s, int exhale_s, int hold_exhale_s,
                                   bool allow_advanced, bool with_sound, std::string* out_err) {
        BreathingPattern chosen{};
        std::string custom_name;

        if (inhale_s > 0 || exhale_s > 0) {
            if (!allow_advanced) {
                if (out_err) {
                    *out_err = "Custom or advanced breathing ratio only opens when explicitly chosen by the user (advanced=true).";
                }
                return false;
            }
            chosen.inhale_seconds = static_cast<uint16_t>(inhale_s > 0 ? inhale_s : 4);
            chosen.hold_after_inhale = static_cast<uint16_t>(std::max(0, hold_inhale_s));
            chosen.exhale_seconds = static_cast<uint16_t>(exhale_s > 0 ? exhale_s : 4);
            chosen.hold_after_exhale = static_cast<uint16_t>(std::max(0, hold_exhale_s));
            chosen.cycles = static_cast<uint8_t>(cycles_override > 0 ? std::clamp(cycles_override, 1, 20) : 5);
            custom_name = FormatRatio(chosen) + (chosen.IsTwoPhase() ? " (2 thì)" : " (Tùy chỉnh)");
            chosen.name = custom_name.c_str();
            StartBreathingPattern(chosen, with_sound, true);
            return true;
        }

        if (!pattern_key.empty()) {
            const BreathingPreset* preset = FindPresetByKeyLocked(pattern_key);
            if (preset != nullptr) {
                if (preset->advanced && !allow_advanced) {
                    if (out_err) {
                        *out_err = "Advanced breathing preset requires explicit user selection (advanced=true).";
                    }
                    return false;
                }
                chosen = preset->pattern;
            } else if (ParseRatioString(pattern_key, &chosen)) {
                if (!allow_advanced) {
                    if (out_err) {
                        *out_err = "Custom/advanced ratio requires explicit user selection (advanced=true).";
                    }
                    return false;
                }
                custom_name = FormatRatio(chosen) + (chosen.IsTwoPhase() ? " (2 thì)" : " (Tùy chỉnh)");
                chosen.name = custom_name.c_str();
            } else {
                if (out_err) {
                    *out_err = "Unknown pattern. Group A: 4-4, 4-6, 4-8, 5-5; Group B: 4-4-4-4, 4-4-6-2, 4-2-6-2.";
                }
                return false;
            }
            if (cycles_override > 0) {
                chosen.cycles = static_cast<uint8_t>(std::clamp(cycles_override, 1, 20));
            }
            StartBreathingPattern(chosen, with_sound, true);
            return true;
        }

        StartBreathing(cycles_override, with_sound);
        return true;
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
        } else if (t == "breathing" || t == "breath") {
            breathing_reminder_enabled_ = enabled;
            if (interval_minutes > 0) breathing_interval_min_ = std::clamp(interval_minutes, 15, 240);
            breathing_rem_sec_ = breathing_interval_min_ * 60;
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
            breathing_reminder_enabled_ = enabled;
            focus_enabled_ = enabled;
            if (enabled) {
                water_rem_sec_ = water_interval_min_ * 60;
                move_rem_sec_ = move_interval_min_ * 60 + 180;
                eyes_rem_sec_ = eyes_interval_min_ * 60 + 60;
                breathing_rem_sec_ = breathing_interval_min_ * 60 + 120;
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
                // A clock reminder created after its target time starts tomorrow,
                // rather than firing immediately because today's minute has passed.
                if (target_min <= now_min) {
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
            if (out_err) {
                *out_err = "Đã đạt giới hạn 10 lời nhắc. Hãy xóa một lời nhắc cũ trước khi tạo thêm.";
            }
            return false;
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
        pending_alerts_.erase(
            std::remove_if(pending_alerts_.begin(), pending_alerts_.end(),
                           [id](const ActiveAlert& a) {
                               return a.kind == AlertKind::Custom && a.source_id == id;
                           }),
            pending_alerts_.end());
        if (alert_.active && alert_.kind == AlertKind::Custom && alert_.source_id == id) {
            alert_ = ActiveAlert{};
            alert_dirty_ = true;
        }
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
        pending_alerts_.erase(
            std::remove_if(pending_alerts_.begin(), pending_alerts_.end(),
                           [](const ActiveAlert& a) { return a.kind == AlertKind::Custom; }),
            pending_alerts_.end());
        if (alert_.active && alert_.kind == AlertKind::Custom) {
            alert_ = ActiveAlert{};
            alert_dirty_ = true;
        }
        SaveRemindersLocked();
    }

    std::string BuildStatusSummary() const {
        std::lock_guard<std::mutex> lock(mutex_);
        char buf[384];
        std::string out;
        std::snprintf(buf, sizeof(buf),
                      "Break: %s (%dm, left %dm%02ds%s)\n"
                      "Daily: water=%s(%dm), move=%s(%dm), eyes=%s(%dm), focus=%s\n"
                      "Breath reminder: %s (%dm)\n"
                      "Quiet: %s (%02d:00-%02d:00)\n",
                      break_enabled_ ? "on" : "off", break_interval_min_,
                      std::max(0, break_rem_sec_ / 60), std::max(0, break_rem_sec_ % 60),
                      snoozed_ ? ", snoozed" : "",
                      water_enabled_ ? "on" : "off", water_interval_min_,
                      move_enabled_ ? "on" : "off", move_interval_min_,
                      eyes_enabled_ ? "on" : "off", eyes_interval_min_,
                      focus_enabled_ ? "on" : "off",
                      breathing_reminder_enabled_ ? "on" : "off", breathing_interval_min_,
                      quiet_enabled_ ? "on" : "off", quiet_start_hour_, quiet_end_hour_);
        out = buf;
        out += "Breathing: ";
        out += active_pattern_name_;
        out += " [";
        out += FormatRatio(active_pattern_);
        out += ", ";
        out += std::to_string(active_pattern_.cycles);
        out += " cycles]\n";
        if (reminders_.empty()) {
            out += "Custom reminders: none";
        } else {
            out += "Custom reminders:\n";
            for (const auto& r : reminders_) {
                if (r.is_clock_time) {
                    std::snprintf(buf, sizeof(buf), "#%d [%02d:%02d%s%s] ",
                                  r.id, r.hour, r.minute,
                                  r.repeat_daily ? " daily" : "",
                                  r.pending ? " pending" : "");
                } else {
                    std::snprintf(buf, sizeof(buf), "#%d [in %dm%s%s] ",
                                  r.id, std::max(0, (r.delay_sec + 59) / 60),
                                  r.repeat_daily ? " daily" : "",
                                  r.pending ? " pending" : "");
                }
                out += buf;
                out += r.title;
                out += "\n";
            }
        }
        if (!pending_alerts_.empty()) {
            out += "Deferred alerts: ";
            out += std::to_string(pending_alerts_.size());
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
        s.phase_duration_ms = PhaseDurationMs(active_pattern_, breathing_phase_);
        s.phase_elapsed_ms = std::clamp(
            static_cast<int>((now_us - breathing_phase_start_us_) / 1000LL),
            0, s.phase_duration_ms);
        s.is_two_phase = active_pattern_.IsTwoPhase();
        s.mode_label = active_pattern_.IsTwoPhase()
                           ? "Thở 2 thì"
                           : (active_pattern_.IsFourPhase() ? "Thở 4 thì" : "Thở tùy chỉnh");
        if (active_pattern_name_.find("Nadi Shodhana") != std::string::npos ||
            active_pattern_name_.find("Ujjayi") != std::string::npos ||
            active_pattern_name_.find("Bhramari") != std::string::npos ||
            active_pattern_name_.find("Dirga") != std::string::npos) {
            s.mode_label = "Yoga · Pranayama";
        }
        s.pattern_name = active_pattern_name_;
        s.ratio_text = FormatRatio(active_pattern_);
        const bool nadi = active_pattern_name_.find("Nadi Shodhana") != std::string::npos;
        const bool ujjayi = active_pattern_name_.find("Ujjayi") != std::string::npos;
        const bool bhramari = active_pattern_name_.find("Bhramari") != std::string::npos;
        const bool dirga = active_pattern_name_.find("Dirga") != std::string::npos;
        switch (breathing_phase_) {
            case BreathPhase::Inhale:
                s.phase_label = "HÍT VÀO";
                s.phase_hint = "Hít vào nhẹ nhàng qua mũi";
                s.accent_hex = 0x34D399;
                break;
            case BreathPhase::Hold:
                s.phase_label = "GIỮ HƠI";
                s.phase_hint = "Thả lỏng vai, không gồng người";
                s.accent_hex = 0xFBBF24;
                break;
            case BreathPhase::Exhale:
                s.phase_label = "THỞ RA";
                s.phase_hint = "Thở ra chậm và đều";
                s.accent_hex = 0x38BDF8;
                break;
            case BreathPhase::Rest:
                s.phase_label = "NGHỈ NHẸ";
                s.phase_hint = "Thư giãn trước chu kỳ mới";
                s.accent_hex = 0xA78BFA;
                break;
        }
        if (nadi && (breathing_phase_ == BreathPhase::Inhale ||
                     breathing_phase_ == BreathPhase::Exhale)) {
            const bool inhale_left = (breathing_cycle_idx_ % 2) == 1;
            if (breathing_phase_ == BreathPhase::Inhale) {
                s.phase_label = inhale_left ? "HÍT MŨI TRÁI" : "HÍT MŨI PHẢI";
                s.phase_hint = inhale_left
                    ? "Bịt nhẹ mũi phải, hít chậm bằng mũi trái"
                    : "Bịt nhẹ mũi trái, hít chậm bằng mũi phải";
            } else {
                s.phase_label = inhale_left ? "THỞ MŨI PHẢI" : "THỞ MŨI TRÁI";
                s.phase_hint = inhale_left
                    ? "Đổi bên: thở ra chậm bằng mũi phải"
                    : "Đổi bên: thở ra chậm bằng mũi trái";
            }
        } else if (ujjayi) {
            s.phase_hint = breathing_phase_ == BreathPhase::Inhale
                ? "Hít qua mũi, khép nhẹ thanh môn tạo tiếng sóng êm"
                : "Thở qua mũi chậm, giữ tiếng thở êm và không gắng sức";
        } else if (bhramari && breathing_phase_ == BreathPhase::Exhale) {
            s.phase_label = "NGÂN TIẾNG ONG";
            s.phase_hint = "Khép môi, thở ra và ngân nhẹ âm “mmm”";
        } else if (dirga) {
            s.phase_hint = breathing_phase_ == BreathPhase::Inhale
                ? "Hít theo 3 phần: bụng → lồng ngực → ngực trên"
                : "Thở ra: ngực trên → lồng ngực → bụng";
        }
        return s;
    }

    bool FormatBreakChip(char* buf, size_t size) const {
        std::lock_guard<std::mutex> lock(mutex_);
        if (!break_enabled_ || pomodoro_mode_active_ || breathing_active_ || alert_.active) {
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

    void StartBreathingPatternLocked(const BreathingPattern& pattern, bool with_sound,
                                     bool save_preference) {
        active_pattern_ = SanitizePattern(pattern, "", &active_pattern_name_);
        // Nadi Shodhana alternates left/right nostrils; one complete round is two cycles.
        if (active_pattern_name_.find("Nadi Shodhana") != std::string::npos &&
            (active_pattern_.cycles % 2) != 0) {
            active_pattern_.cycles = static_cast<uint8_t>(
                std::min<int>(20, static_cast<int>(active_pattern_.cycles) + 1));
        }
        breathing_active_ = true;
        breathing_sound_ = with_sound;
        breathing_cycles_total_ = active_pattern_.cycles;
        breathing_cycle_idx_ = 1;
        breathing_phase_ = BreathPhase::Inhale;
        breathing_phase_start_us_ = esp_timer_get_time();
        breathing_phase_announced_ = false;
        if (save_preference) {
            SaveBreathingPatternLocked();
        }
        // Pause the visible alert and restore it after the breathing session.
        if (alert_.active && pending_alerts_.size() < kMaxPendingAlerts) {
            ActiveAlert paused = alert_;
            alert_ = ActiveAlert{};
            EnqueuePendingAlertLocked(paused, true);
            alert_dirty_ = true;
        }
        // If the queue is full, keep the active alert in place; the breathing
        // overlay takes visual priority and the alert remains available afterward.
    }

    static int PhaseDurationMs(const BreathingPattern& pat, BreathPhase p) {
        switch (p) {
            case BreathPhase::Inhale: return std::max<int>(1, pat.inhale_seconds) * 1000;
            case BreathPhase::Hold: return static_cast<int>(pat.hold_after_inhale) * 1000;
            case BreathPhase::Exhale: return std::max<int>(1, pat.exhale_seconds) * 1000;
            case BreathPhase::Rest: return static_cast<int>(pat.hold_after_exhale) * 1000;
        }
        return 4000;
    }

    static BreathPhase NextRawPhase(BreathPhase p) {
        switch (p) {
            case BreathPhase::Inhale: return BreathPhase::Hold;
            case BreathPhase::Hold: return BreathPhase::Exhale;
            case BreathPhase::Exhale: return BreathPhase::Rest;
            case BreathPhase::Rest: return BreathPhase::Inhale;
        }
        return BreathPhase::Inhale;
    }

    void UpdateBreathingLocked(int64_t now_us, TickResult* res) {
        while (breathing_active_) {
            const int dur_ms = PhaseDurationMs(active_pattern_, breathing_phase_);
            if (dur_ms <= 0) {
                // Defensive fallback: zero-length stages are skipped by the transition loop.
                breathing_phase_ = NextRawPhase(breathing_phase_);
                breathing_phase_start_us_ = now_us;
                breathing_phase_announced_ = false;
                continue;
            }
            const int64_t elapsed_us = now_us - breathing_phase_start_us_;
            if (elapsed_us < static_cast<int64_t>(dur_ms) * 1000LL) {
                break;
            }

            // Preserve the original phase boundary so a delayed Tick does not stretch the session.
            breathing_phase_start_us_ += static_cast<int64_t>(dur_ms) * 1000LL;
            BreathPhase candidate = breathing_phase_;
            for (int step = 0; step < 4; ++step) {
                candidate = NextRawPhase(candidate);
                if (candidate == BreathPhase::Inhale) {
                    if (breathing_cycle_idx_ >= breathing_cycles_total_) {
                        breathing_active_ = false;
                        res->breathing_just_finished = true;
                        if (breathing_sound_) res->play_complete_sound = true;
                        const std::string ratio = FormatRatio(active_pattern_);
                        char msg[112];
                        std::snprintf(msg, sizeof(msg), "Hoàn thành %d chu kỳ (%s)!",
                                      breathing_cycles_total_, ratio.c_str());
                        res->completion_toast = msg;
                        return;
                    }
                    ++breathing_cycle_idx_;
                }
                if (PhaseDurationMs(active_pattern_, candidate) > 0) {
                    break;
                }
            }
            breathing_phase_ = candidate;
            breathing_phase_announced_ = false;
        }

        if (!breathing_phase_announced_) {
            breathing_phase_announced_ = true;
            if (breathing_sound_ && breathing_phase_ == BreathPhase::Inhale) {
                res->play_phase_sound = true;
            }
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

    void EnqueuePendingAlertLocked(const ActiveAlert& item, bool front = false) {
        // A custom reminder stays marked pending until it is dismissed/expired.
        // Do not enqueue a second copy while the first copy is currently visible.
        if (alert_.active && alert_.kind == item.kind && alert_.title == item.title &&
            alert_.source_id == item.source_id) {
            return;
        }
        for (const auto& queued : pending_alerts_) {
            if (queued.kind == item.kind && queued.title == item.title &&
                queued.source_id == item.source_id) {
                return;
            }
        }
        if (pending_alerts_.size() >= kMaxPendingAlerts) {
            ESP_LOGW(kTag, "Pending reminder queue is full; keeping custom reminders pending for retry");
            return;
        }
        if (front) pending_alerts_.push_front(item);
        else pending_alerts_.push_back(item);
    }

    void FinalizeCustomReminderLocked(int id) {
        if (id <= 0) return;
        auto it = std::find_if(reminders_.begin(), reminders_.end(),
                               [id](const CustomReminder& r) { return r.id == id; });
        if (it == reminders_.end() || !it->pending) return;
        if (it->repeat_daily) {
            it->pending = false;
            if (it->is_clock_time) {
                const std::time_t now = std::time(nullptr);
                if (now >= 1700000000) {
                    std::tm local{};
                    localtime_r(&now, &local);
                    it->last_fired_ymd = (local.tm_year + 1900) * 10000 +
                                         (local.tm_mon + 1) * 100 + local.tm_mday;
                } else {
                    it->last_fired_ymd = it->pending_ymd;
                }
            } else {
                const std::time_t now = std::time(nullptr);
                it->target_epoch = (now >= 1700000000)
                    ? static_cast<int64_t>(now) + 24 * 60 * 60 : 0;
                it->delay_sec = 24 * 60 * 60;
            }
            it->pending_ymd = 0;
        } else {
            reminders_.erase(it);
        }
        SaveRemindersLocked();
    }

    void ActivateNextAlertLocked(TickResult* res) {
        if (alert_.active || breathing_active_ || pending_alerts_.empty()) return;
        alert_ = std::move(pending_alerts_.front());
        pending_alerts_.pop_front();
        alert_dirty_ = false;
        res->alert_changed = true;
        res->play_alert_sound = true;
        res->alert_toast = alert_.title;
    }

    void TriggerAlertLocked(AlertKind kind, const char* tag, const std::string& title,
                            const std::string& body, const char* hint,
                            uint32_t accent_hex, int show_sec, TickResult* res,
                            int source_id = 0) {
        ActiveAlert item;
        item.active = true;
        item.kind = kind;
        item.tag = tag;
        item.title = title;
        item.body = body;
        item.hint = hint;
        item.accent_hex = accent_hex;
        item.remaining_show_sec = show_sec;
        item.source_id = source_id;
        if (alert_.active && alert_.kind == kind && alert_.title == title &&
            alert_.source_id == source_id) {
            return;
        }
        EnqueuePendingAlertLocked(item);
    }

    void ResetBreakCountdownLocked() {
        break_rem_sec_ = break_interval_min_ * 60;
    }

    void StepOneSecondLocked(int step_sec, TickResult* res) {
        if (alert_.active) {
            alert_.remaining_show_sec -= step_sec;
            if (alert_.remaining_show_sec <= 0) {
                const bool was_break = (alert_.kind == AlertKind::Break);
                const int completed_custom_id =
                    (alert_.kind == AlertKind::Custom) ? alert_.source_id : 0;
                alert_ = ActiveAlert{};
                if (completed_custom_id > 0) {
                    FinalizeCustomReminderLocked(completed_custom_id);
                }
                res->alert_changed = true;
                if (was_break) {
                    snoozed_ = false;
                    ResetBreakCountdownLocked();
                    if (focus_enabled_ && !pomodoro_mode_active_) focus_after_break_sec_ = 5 * 60;
                }
            }
        }

        const std::time_t now = std::time(nullptr);
        std::tm local{};
        bool has_time = false;
        int ymd = 0;
        int now_minute = -1;
        if (now >= 1700000000) {
            localtime_r(&now, &local);
            has_time = true;
            ymd = (local.tm_year + 1900) * 10000 + (local.tm_mon + 1) * 100 + local.tm_mday;
            now_minute = local.tm_hour * 60 + local.tm_min;
        }
        const bool quiet = IsQuietHourLocked(now, has_time ? &local : nullptr);

        // Custom reminders: catch missed clock minutes, persist their pending state, and
        // do not consume one-shot reminders until the alert is actually shown.
        bool reminders_modified = false;
        for (size_t i = 0; i < reminders_.size(); ++i) {
            auto& r = reminders_[i];
            if (!r.enabled) continue;

            if (!r.pending) {
                bool due = false;
                if (r.is_clock_time) {
                    const int target_minute = r.hour * 60 + r.minute;
                    due = has_time && r.last_fired_ymd != ymd && now_minute >= target_minute;
                } else if (r.target_epoch > 0) {
                    due = has_time && static_cast<int64_t>(now) >= r.target_epoch;
                } else {
                    r.delay_sec = std::max(0, r.delay_sec - step_sec);
                    due = r.delay_sec <= 0;
                }

                if (due) {
                    r.pending = true;
                    r.pending_ymd = has_time ? ymd : 0;
                    reminders_modified = true;
                }
            }

            if (r.pending) {
                char time_note[64];
                if (r.is_clock_time) {
                    std::snprintf(time_note, sizeof(time_note), "Lịch %02d:%02d · giờ thiết bị",
                                  r.hour, r.minute);
                } else if (has_time) {
                    std::snprintf(time_note, sizeof(time_note), "Đã đến thời điểm nhắc");
                } else {
                    std::snprintf(time_note, sizeof(time_note), "Bộ đếm trên thiết bị đã hết");
                }
                TriggerAlertLocked(AlertKind::Custom, "LỜI NHẮC", r.title, time_note,
                                   "Nhấn BOOT để đóng", 0xFBBF24, 60, res, r.id);
            }
        }
        if (reminders_modified) SaveRemindersLocked();

        // A running breathing session pauses lower-priority countdowns. Custom items above
        // remain queued and will be delivered after the session.
        if (breathing_active_) return;

        // Quiet hours defer every queued alert; nothing is consumed until quiet ends.
        if (quiet) return;

        if (!pomodoro_mode_active_ && focus_enabled_ && focus_after_break_sec_ > 0) {
            focus_after_break_sec_ -= step_sec;
            if (focus_after_break_sec_ <= 0) {
                focus_after_break_sec_ = -1;
                TriggerAlertLocked(AlertKind::Focus, "TẬP TRUNG",
                                   "Quay lại làm việc",
                                   "Hết 5 phút nghỉ ngơi · Bắt đầu nhịp mới!",
                                   "Nhấn BOOT để đóng", 0x34D399, 45, res);
            }
        }

        // Smart break remains counted while quiet; its alert is deferred by the queue.
        if (break_enabled_ && !pomodoro_mode_active_) {
            break_rem_sec_ -= step_sec;
            if (break_rem_sec_ <= 0) {
                char msg[96];
                std::snprintf(msg, sizeof(msg),
                              "Bạn đã làm việc %d phút · Hãy thư giãn 5 phút!",
                              snoozed_ ? 5 : break_interval_min_);
                snoozed_ = false;
                ResetBreakCountdownLocked();
                TriggerAlertLocked(AlertKind::Break, "NGHỈ NGƠI",
                                   "Đến giờ nghỉ giải lao", msg,
                                   "BOOT: Hoãn 5p · Giữ/2x: Bỏ qua", 0xF97316, 120, res);
            }
        }

        if (eyes_enabled_) {
            eyes_rem_sec_ -= step_sec;
            if (eyes_rem_sec_ <= 0) {
                eyes_rem_sec_ = eyes_interval_min_ * 60;
                TriggerAlertLocked(AlertKind::Eyes, "THƯ GIÃN MẮT",
                                   "Nhìn xa 20 giây",
                                   "Quy tắc 20-20-20 · Chớp mắt đều giảm mỏi",
                                   "Nhấn BOOT để đóng", 0x38BDF8, 45, res);
            }
        }

        if (move_enabled_) {
            move_rem_sec_ -= step_sec;
            if (move_rem_sec_ <= 0) {
                move_rem_sec_ = move_interval_min_ * 60;
                TriggerAlertLocked(AlertKind::Move, "VẬN ĐỘNG",
                                   "Đứng dậy vươn vai",
                                   "Đi lại 1–2 phút và xoay nhẹ cổ vai gáy",
                                   "Nhấn BOOT để đóng", 0xA78BFA, 45, res);
            }
        }

        if (water_enabled_) {
            water_rem_sec_ -= step_sec;
            if (water_rem_sec_ <= 0) {
                water_rem_sec_ = water_interval_min_ * 60;
                TriggerAlertLocked(AlertKind::Water, "UỐNG NƯỚC",
                                   "Bổ sung nước ngay",
                                   "Uống 1 ngụm nước lọc giúp tỉnh táo hơn",
                                   "Nhấn BOOT để đóng", 0x06B6D4, 45, res);
            }
        }

        if (breathing_reminder_enabled_) {
            breathing_rem_sec_ -= step_sec;
            if (breathing_rem_sec_ <= 0) {
                breathing_rem_sec_ = breathing_interval_min_ * 60;
                TriggerAlertLocked(AlertKind::Breathing, "BREATHING COACH",
                                   "Nghỉ 2 phút để điều hòa nhịp thở",
                                   "Ngồi thoải mái và thở nhẹ theo hướng dẫn Moji",
                                   "Giữ BOOT để bắt đầu bài thở", 0x34D399, 60, res);
            }
        }

        if (!pomodoro_mode_active_ && focus_enabled_ && has_time &&
            local.tm_min == 30 && (local.tm_hour == 8 || local.tm_hour == 13)) {
            const int slot_key = ymd * 100 + local.tm_hour;
            if (last_daily_focus_slot_ != slot_key) {
                last_daily_focus_slot_ = slot_key;
                TriggerAlertLocked(AlertKind::Focus, "TẬP TRUNG",
                                   "Bắt đầu phiên tập trung",
                                   local.tm_hour < 12 ? "Chào buổi sáng · Làm việc hiệu quả!"
                                                      : "Vào ca chiều · Giữ nhịp tập trung!",
                                   "Nhấn BOOT để đóng", 0x34D399, 45, res);
            }
        }

        ActivateNextAlertLocked(res);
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
            int m_en = 1, m_min = 60, e_en = 1, e_min = 15;
            int f_en = 1, q_en = 1, q_s = 22, q_e = 8, next_id = 1;
            int br_en = 0, br_min = 60;
            const int parsed = std::sscanf(
                cfg.c_str(), "%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d",
                &b_en, &b_min, &w_en, &w_min, &m_en, &m_min, &e_en, &e_min,
                &f_en, &q_en, &q_s, &q_e, &next_id, &br_en, &br_min);
            if (parsed >= 13) {
                break_enabled_ = (b_en != 0);
                break_interval_min_ = NormalizeBreakInterval(b_min);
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
                if (parsed >= 15) {
                    breathing_reminder_enabled_ = (br_en != 0);
                    breathing_interval_min_ = std::clamp(br_min, 15, 240);
                }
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
            int pending = 0, pending_ymd = 0, consumed = 0;
            long long ep = 0;
            int parsed = 0;
            if (raw.rfind("v2|", 0) == 0) {
                const std::string payload = raw.substr(3);
                parsed = std::sscanf(payload.c_str(),
                    "%d|%d|%d|%d|%d|%d|%d|%lld|%d|%d|%d|%n",
                    &id, &en, &rep, &clk, &hh, &mm, &dly, &ep, &ymd,
                    &pending, &pending_ymd, &consumed);
            } else {
                parsed = std::sscanf(raw.c_str(),
                    "%d|%d|%d|%d|%d|%d|%d|%lld|%d|%n",
                    &id, &en, &rep, &clk, &hh, &mm, &dly, &ep, &ymd, &consumed);
            }
            const size_t payload_offset = raw.rfind("v2|", 0) == 0 ? 3 : 0;
            if (parsed >= (raw.rfind("v2|", 0) == 0 ? 11 : 9) &&
                consumed > 0 && static_cast<size_t>(consumed) <= raw.size() - payload_offset) {
                r.id = id;
                r.enabled = (en != 0);
                r.repeat_daily = (rep != 0);
                r.is_clock_time = (clk != 0);
                r.hour = std::clamp(hh, 0, 23);
                r.minute = std::clamp(mm, 0, 59);
                r.delay_sec = std::max(0, dly);
                r.target_epoch = static_cast<int64_t>(ep);
                r.last_fired_ymd = ymd;
                r.pending = (pending != 0);
                r.pending_ymd = pending_ymd;
                r.title = raw.substr(payload_offset + static_cast<size_t>(consumed));
                reminders_.push_back(std::move(r));
            }
        }

        const std::string bpat = settings.GetString("b_pat", "");
        if (!bpat.empty()) {
            int inh = 4, h1 = 4, exh = 6, h2 = 2, cyc = 8, consumed = 0;
            if (std::sscanf(bpat.c_str(), "%d|%d|%d|%d|%d|%n",
                            &inh, &h1, &exh, &h2, &cyc, &consumed) >= 5 &&
                consumed > 0 && static_cast<size_t>(consumed) <= bpat.size()) {
                BreathingPattern loaded{};
                loaded.inhale_seconds = static_cast<uint16_t>(inh);
                loaded.hold_after_inhale = static_cast<uint16_t>(h1);
                loaded.exhale_seconds = static_cast<uint16_t>(exh);
                loaded.hold_after_exhale = static_cast<uint16_t>(h2);
                loaded.cycles = static_cast<uint8_t>(cyc);
                const std::string saved_name = bpat.substr(static_cast<size_t>(consumed));
                loaded.name = saved_name.c_str();
                active_pattern_ = SanitizePattern(loaded, "4-4-6-2 Moji Signature", &active_pattern_name_);
            }
        }
    }

    void SaveBreathingPatternLocked() const {
        Settings settings(kNvsNs, true);
        char prefix[64];
        std::snprintf(prefix, sizeof(prefix), "%u|%u|%u|%u|%u|",
                      static_cast<unsigned>(active_pattern_.inhale_seconds),
                      static_cast<unsigned>(active_pattern_.hold_after_inhale),
                      static_cast<unsigned>(active_pattern_.exhale_seconds),
                      static_cast<unsigned>(active_pattern_.hold_after_exhale),
                      static_cast<unsigned>(active_pattern_.cycles));
        settings.SetString("b_pat", std::string(prefix) + active_pattern_name_);
    }

    void SaveConfigLocked() const {
        Settings settings(kNvsNs, true);
        char buf[160];
        std::snprintf(buf, sizeof(buf), "%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d",
                      break_enabled_ ? 1 : 0, break_interval_min_,
                      water_enabled_ ? 1 : 0, water_interval_min_,
                      move_enabled_ ? 1 : 0, move_interval_min_,
                      eyes_enabled_ ? 1 : 0, eyes_interval_min_,
                      focus_enabled_ ? 1 : 0, quiet_enabled_ ? 1 : 0,
                      quiet_start_hour_, quiet_end_hour_, next_reminder_id_,
                      breathing_reminder_enabled_ ? 1 : 0, breathing_interval_min_);
        settings.SetString("cfg", buf);
    }

    void SaveRemindersLocked() const {
        Settings settings(kNvsNs, true);
        char key[16];
        char prefix[160];
        for (size_t i = 0; i < kMaxCustomReminders; ++i) {
            std::snprintf(key, sizeof(key), "rem_%u", static_cast<unsigned>(i));
            if (i < reminders_.size()) {
                const auto& r = reminders_[i];
                std::snprintf(prefix, sizeof(prefix), "v2|%d|%d|%d|%d|%d|%d|%d|%lld|%d|%d|%d|",
                              r.id, r.enabled ? 1 : 0, r.repeat_daily ? 1 : 0,
                              r.is_clock_time ? 1 : 0, r.hour, r.minute,
                              r.delay_sec, static_cast<long long>(r.target_epoch),
                              r.last_fired_ymd, r.pending ? 1 : 0, r.pending_ymd);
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
    int eyes_interval_min_ = 15;
    int eyes_rem_sec_ = 900;

    bool focus_enabled_ = true;
    int focus_after_break_sec_ = -1;
    int last_daily_focus_slot_ = 0;

    bool quiet_enabled_ = true;
    int quiet_start_hour_ = 22;
    int quiet_end_hour_ = 8;

    // Breathing Coach
    bool breathing_reminder_enabled_ = false;
    int breathing_interval_min_ = 60;
    int breathing_rem_sec_ = 3600;
    std::string active_pattern_name_ = "4-4-6-2 Moji Signature";
    BreathingPattern active_pattern_{active_pattern_name_.c_str(), 4, 4, 6, 2, 8};
    bool breathing_active_ = false;
    bool breathing_sound_ = true;
    int breathing_cycles_total_ = 8;
    int breathing_cycle_idx_ = 1;
    BreathPhase breathing_phase_ = BreathPhase::Inhale;
    int64_t breathing_phase_start_us_ = 0;
    bool breathing_phase_announced_ = false;

    // Pomodoro session temporarily owns work/break scheduling.
    bool pomodoro_mode_active_ = false;

    // Active Alert Banner
    ActiveAlert alert_{};
    bool alert_dirty_ = false;

    // Custom Voice Reminders
    int next_reminder_id_ = 1;
    std::vector<CustomReminder> reminders_;
    std::deque<ActiveAlert> pending_alerts_;
};

}  // namespace moji_wellness
