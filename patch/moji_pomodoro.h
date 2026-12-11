#pragma once

#include <esp_timer.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <mutex>
#include <string>

namespace moji_pomodoro {

inline constexpr const char* kTag = "MojiPomodoro";

enum class Phase : uint8_t { Focus, ShortBreak, LongBreak };
enum class State : uint8_t { Idle, Running, Paused, AwaitingTransition };

struct Snapshot {
    State state = State::Idle;
    Phase phase = Phase::Focus;
    Phase next_phase = Phase::Focus;
    int remaining_seconds = 0;
    int duration_seconds = 0;
    int completed_in_cycle = 0;
    int completed_total = 0;
    int sessions_per_cycle = 4;
    bool breathing_suggestion = false;
    std::string task;
};

struct TickResult {
    bool state_changed = false;
    bool transition_due = false;
    std::string message;
};

// Deterministic timer state machine. It owns no audio, display, network or
// FreeRTOS task. The LVGL timer calls Tick(); all sound remains in the
// existing Application::PlaySound / AudioService pipeline.
class PomodoroManager {
public:
    static PomodoroManager& GetInstance() {
        static PomodoroManager instance;
        return instance;
    }

    PomodoroManager(const PomodoroManager&) = delete;
    PomodoroManager& operator=(const PomodoroManager&) = delete;

    bool Start(const std::string& task = "") {
        std::lock_guard<std::mutex> lock(mutex_);
        if (state_ != State::Idle) return false;

        task_ = SanitizeTask(task);
        phase_ = Phase::Focus;
        next_phase_ = Phase::Focus;
        state_ = State::Running;
        completed_in_cycle_ = 0;
        completed_total_ = 0;
        remaining_ms_ = DurationMs(phase_);
        phase_end_us_ = esp_timer_get_time() + remaining_ms_ * 1000LL;
        return true;
    }

    bool Pause() {
        std::lock_guard<std::mutex> lock(mutex_);
        if (state_ != State::Running) return false;
        const int64_t now = esp_timer_get_time();
        remaining_ms_ = std::max<int64_t>(0, phase_end_us_ - now) / 1000LL;
        state_ = State::Paused;
        return true;
    }

    bool Resume() {
        std::lock_guard<std::mutex> lock(mutex_);
        if (state_ != State::Paused) return false;
        remaining_ms_ = std::max<int64_t>(0, remaining_ms_);
        phase_end_us_ = esp_timer_get_time() + remaining_ms_ * 1000LL;
        state_ = State::Running;
        return true;
    }

    // Manual transition: called only after the user presses BOOT or confirms
    // through MCP. The next phase never starts automatically.
    bool ConfirmTransition() {
        std::lock_guard<std::mutex> lock(mutex_);
        if (state_ != State::AwaitingTransition) return false;

        if (phase_ == Phase::LongBreak && next_phase_ == Phase::Focus) {
            completed_in_cycle_ = 0;
        }
        phase_ = next_phase_;
        remaining_ms_ = DurationMs(phase_);
        phase_end_us_ = esp_timer_get_time() + remaining_ms_ * 1000LL;
        state_ = State::Running;
        return true;
    }

    bool Stop() {
        std::lock_guard<std::mutex> lock(mutex_);
        if (state_ == State::Idle) return false;
        state_ = State::Idle;
        phase_ = Phase::Focus;
        next_phase_ = Phase::Focus;
        remaining_ms_ = 0;
        phase_end_us_ = 0;
        task_.clear();
        completed_in_cycle_ = 0;
        return true;
    }

    void ResetStatistics() {
        std::lock_guard<std::mutex> lock(mutex_);
        if (state_ != State::Idle) return;
        completed_in_cycle_ = 0;
        completed_total_ = 0;
        task_.clear();
    }

    TickResult Tick() {
        std::lock_guard<std::mutex> lock(mutex_);
        TickResult result;
        if (state_ != State::Running) return result;

        const int64_t now = esp_timer_get_time();
        const int64_t remaining_us = phase_end_us_ - now;
        if (remaining_us > 0) return result;

        remaining_ms_ = 0;
        state_ = State::AwaitingTransition;
        if (phase_ == Phase::Focus) {
            ++completed_in_cycle_;
            ++completed_total_;
            next_phase_ = completed_in_cycle_ >= kSessionsPerCycle
                              ? Phase::LongBreak
                              : Phase::ShortBreak;
        } else {
            next_phase_ = Phase::Focus;
        }

        result.state_changed = true;
        result.transition_due = true;
        result.message = TransitionMessageLocked();
        return result;
    }

    Snapshot GetSnapshot() const {
        std::lock_guard<std::mutex> lock(mutex_);
        Snapshot s;
        s.state = state_;
        s.phase = phase_;
        s.next_phase = next_phase_;
        s.duration_seconds = DurationSeconds(phase_);
        s.completed_in_cycle = completed_in_cycle_;
        s.completed_total = completed_total_;
        s.sessions_per_cycle = kSessionsPerCycle;
        s.task = task_;

        int64_t remaining_ms = remaining_ms_;
        if (state_ == State::Running) {
            remaining_ms = std::max<int64_t>(0, phase_end_us_ - esp_timer_get_time()) / 1000LL;
        } else if (state_ == State::AwaitingTransition || state_ == State::Idle) {
            remaining_ms = 0;
        }
        s.remaining_seconds = static_cast<int>((remaining_ms + 999) / 1000);
        const bool break_phase =
            phase_ == Phase::ShortBreak || phase_ == Phase::LongBreak;
        const bool next_is_break =
            next_phase_ == Phase::ShortBreak || next_phase_ == Phase::LongBreak;
        s.breathing_suggestion =
            ((state_ == State::Running || state_ == State::Paused) && break_phase) ||
            (state_ == State::AwaitingTransition && next_is_break);
        return s;
    }

    std::string BuildStatusSummary() const {
        const Snapshot s = GetSnapshot();
        char buf[192];
        const char* state = StateName(s.state);
        const char* phase = PhaseName(s.phase);
        const char* next = PhaseName(s.next_phase);
        const int mm = s.remaining_seconds / 60;
        const int ss = s.remaining_seconds % 60;
        const bool focus_is_active =
            s.phase == Phase::Focus &&
            (s.state == State::Running || s.state == State::Paused);
        const int session_index = std::min(
            s.completed_in_cycle + (focus_is_active ? 1 : 0), kSessionsPerCycle);
        std::snprintf(buf, sizeof(buf),
                      "Pomodoro: %s | %s | %02d:%02d | phiên %d/%d | hoàn thành %d",
                      state, phase, mm, ss, session_index,
                      kSessionsPerCycle, s.completed_total);
        std::string out(buf);
        if (s.state == State::AwaitingTransition) {
            out += " | Chờ xác nhận: ";
            out += next;
        }
        if (!s.task.empty()) {
            out += " | Công việc: ";
            out += s.task;
        }
        if (s.breathing_suggestion) {
            out += " | Gợi ý: Breathing Coach (không tự khởi động)";
        }
        return out;
    }

    static const char* PhaseName(Phase p) {
        switch (p) {
            case Phase::Focus: return "FOCUS";
            case Phase::ShortBreak: return "SHORT BREAK";
            case Phase::LongBreak: return "LONG BREAK";
        }
        return "FOCUS";
    }

    static const char* PhaseNameVi(Phase p) {
        switch (p) {
            case Phase::Focus: return "TẬP TRUNG";
            case Phase::ShortBreak: return "NGHỈ NGẮN";
            case Phase::LongBreak: return "NGHỈ DÀI";
        }
        return "TẬP TRUNG";
    }

    static const char* StateName(State s) {
        switch (s) {
            case State::Idle: return "IDLE";
            case State::Running: return "RUNNING";
            case State::Paused: return "PAUSED";
            case State::AwaitingTransition: return "WAIT_CONFIRM";
        }
        return "IDLE";
    }

    static const char* StateNameVi(State s) {
        switch (s) {
            case State::Idle: return "SẴN SÀNG";
            case State::Running: return "ĐANG CHẠY";
            case State::Paused: return "TẠM DỪNG";
            case State::AwaitingTransition: return "CHỜ XÁC NHẬN";
        }
        return "SẴN SÀNG";
    }

private:
    static constexpr int kFocusMinutes = 25;
    static constexpr int kShortBreakMinutes = 5;
    static constexpr int kLongBreakMinutes = 15;
    static constexpr int kSessionsPerCycle = 4;

    PomodoroManager() = default;

    static int64_t DurationMs(Phase phase) {
        return static_cast<int64_t>(DurationSeconds(phase)) * 1000LL;
    }

    static int DurationSeconds(Phase phase) {
        switch (phase) {
            case Phase::Focus: return kFocusMinutes * 60;
            case Phase::ShortBreak: return kShortBreakMinutes * 60;
            case Phase::LongBreak: return kLongBreakMinutes * 60;
        }
        return kFocusMinutes * 60;
    }

    static std::string SanitizeTask(const std::string& raw) {
        std::string clean;
        clean.reserve(std::min<std::size_t>(raw.size(), 48));
        for (char c : raw) {
            if (c == '\n' || c == '\r' || c == '|' || c == '\t') c = ' ';
            if (clean.size() >= 48) break;
            clean.push_back(c);
        }
        while (!clean.empty() && clean.back() == ' ') clean.pop_back();
        return clean;
    }

    std::string TransitionMessageLocked() const {
        if (phase_ == Phase::Focus) {
            return next_phase_ == Phase::LongBreak
                ? "Hoàn thành 4 phiên tập trung. BOOT để bắt đầu nghỉ dài 15 phút."
                : "Hoàn thành phiên tập trung. BOOT để bắt đầu nghỉ ngắn 5 phút.";
        }
        return phase_ == Phase::LongBreak
            ? "Đã hết nghỉ dài. BOOT để bắt đầu chu kỳ tập trung mới."
            : "Đã hết nghỉ ngắn. BOOT để tiếp tục phiên tập trung.";
    }

    mutable std::mutex mutex_;
    State state_ = State::Idle;
    Phase phase_ = Phase::Focus;
    Phase next_phase_ = Phase::Focus;
    int64_t phase_end_us_ = 0;
    int64_t remaining_ms_ = 0;
    int completed_in_cycle_ = 0;
    int completed_total_ = 0;
    std::string task_;
};

}  // namespace moji_pomodoro
