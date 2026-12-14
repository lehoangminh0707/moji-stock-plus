#!/usr/bin/env python3
"""Apply Movecall Moji Smart Display + Lunar + Vietnamese + Alexa overlay to XiaoZhi v2.6.0.

Narrow board-local patch: retains each board's upstream audio/network/OTA/GPIO drivers
and adds 5 responsive LVGL standby pages (Analog, Digital, Lunar, Weather, Emotion)
for circular Moji and landscape 320x240 Quandong displays, plus native XiaoZhi
Assistant/chat UI, Vietnamese fonts, BOOT double-click page switching and MCP controls.
Safe to rerun on the same source.
"""
from __future__ import annotations

import argparse
import re
import shutil
import subprocess
import sys
from pathlib import Path

MARKER = "MOJI_SMART_DISPLAY_V2"

CUSTOM_DISPLAY_CLASS = r'''class CustomLcdDisplay : public SpiLcdDisplay {
private:
    enum class DashboardPage { Analog, Digital, Lunar, Weather, Emotion, Assistant };

    struct WeatherIconWidgets {
        lv_obj_t* root = nullptr;
        lv_obj_t* sun = nullptr;
        lv_obj_t* cloud_main = nullptr;
        lv_obj_t* cloud_left = nullptr;
        lv_obj_t* cloud_right = nullptr;
        lv_obj_t* drop1 = nullptr;
        lv_obj_t* drop2 = nullptr;
    };

    struct HoangDaoPalette {
        uint32_t bg_inner;
        uint32_t bg_outer;
        uint32_t ring;
        uint32_t tick_card;
        uint32_t tick_major;
        uint32_t tick_minor;
        uint32_t pill_bg;
        uint32_t day_badge_bg;
        uint32_t day_badge_text;
        uint32_t date_text;
        uint32_t lunar_text;
        uint32_t hour_hand;
        uint32_t min_hand;
        uint32_t sec_hand;
        uint32_t time_text;
        uint32_t sec_text;
        uint32_t arc;
        uint32_t hour_badge_bg;
        uint32_t hour_badge_text;
    };

    static HoangDaoPalette BuildPalette(bool good_day, bool good_hour, bool synced) {
        HoangDaoPalette p{};
        if (!synced) {
            p.bg_inner = 0x0A1525;
            p.bg_outer = 0x060B14;
            p.ring = 0x1E293B;
            p.tick_card = 0x38BDF8;
            p.tick_major = 0xCBD5E1;
            p.tick_minor = 0x334155;
            p.pill_bg = 0x111C31;
            p.day_badge_bg = 0x1E293B;
            p.day_badge_text = 0xCBD5E1;
            p.date_text = 0xE2E8F0;
            p.lunar_text = 0xFDE68A;
            p.hour_hand = 0xF8FAFC;
            p.min_hand = 0x38BDF8;
            p.sec_hand = 0xF97316;
            p.time_text = 0xFFFFFF;
            p.sec_text = 0x38BDF8;
            p.arc = 0x38BDF8;
            p.hour_badge_bg = 0x1E293B;
            p.hour_badge_text = 0xCBD5E1;
            return p;
        }
        if (good_day) {
            p.bg_inner = 0x0C3240;
            p.bg_outer = 0x05151C;
            p.ring = 0x10B981;
            p.tick_card = 0xFBBF24;
            p.tick_major = 0xA7F3D0;
            p.tick_minor = 0x1E4E5A;
            p.pill_bg = 0x0E3A47;
            p.day_badge_bg = 0x065F46;
            p.day_badge_text = 0x6EE7B7;
            p.date_text = 0xE0F2FE;
            p.lunar_text = 0xFDE68A;
        } else {
            p.bg_inner = 0x242933;
            p.bg_outer = 0x12151B;
            p.ring = 0x525C6E;
            p.tick_card = 0x94A3B8;
            p.tick_major = 0x64748B;
            p.tick_minor = 0x333B48;
            p.pill_bg = 0x272D38;
            p.day_badge_bg = 0x333945;
            p.day_badge_text = 0xCBD5E1;
            p.date_text = 0xCBD5E1;
            p.lunar_text = 0x94A3B8;
        }
        if (good_hour) {
            p.hour_hand = 0xFBBF24;
            p.min_hand = 0x34D399;
            p.sec_hand = 0xF97316;
            p.time_text = 0xFFFFFF;
            p.sec_text = 0x34D399;
            p.arc = 0xFBBF24;
            p.hour_badge_bg = 0x78350F;
            p.hour_badge_text = 0xFDE68A;
        } else if (good_day) {
            // Hac-hour hands stay neutral and softly desaturated on the Hoang Dao teal.
            p.hour_hand = 0xCBD5E1;
            p.min_hand = 0x94A3B8;
            p.sec_hand = 0x64748B;
            p.time_text = 0xF1F5F9;
            p.sec_text = 0xCBD5E1;
            p.arc = 0x64748B;
            p.hour_badge_bg = 0x173B45;
            p.hour_badge_text = 0xCBD5E1;
        } else {
            // On the Hac Dao gray background, use clear silver/slate hands, not bright accents.
            p.hour_hand = 0xE2E8F0;
            p.min_hand = 0xA8B2C2;
            p.sec_hand = 0x718096;
            p.time_text = 0xE2E8F0;
            p.sec_text = 0xA8B2C2;
            p.arc = 0x718096;
            p.hour_badge_bg = 0x333B48;
            p.hour_badge_text = 0xCBD5E1;
        }
        return p;
    }

    lv_obj_t* dashboard_root_ = nullptr;
    lv_obj_t* analog_page_ = nullptr;
    lv_obj_t* digital_page_ = nullptr;
    lv_obj_t* lunar_page_ = nullptr;
    lv_obj_t* weather_page_ = nullptr;
    lv_obj_t* emotion_page_ = nullptr;

    // Analog widgets
    lv_obj_t* analog_outer_ring_ = nullptr;
    lv_obj_t* analog_ticks_[60]{};
    lv_obj_t* analog_cardinal_labels_[4]{};
    lv_obj_t* analog_date_pill_ = nullptr;
    lv_obj_t* analog_date_label_ = nullptr;
    lv_obj_t* analog_hd_pill_ = nullptr;
    lv_obj_t* analog_hd_label_ = nullptr;
    lv_obj_t* hour_hand_ = nullptr;
    lv_obj_t* minute_hand_ = nullptr;
    lv_obj_t* second_hand_ = nullptr;
    lv_obj_t* analog_center_dot_ = nullptr;
    lv_point_precise_t tick_points_[60][2]{};
    lv_point_precise_t hour_points_[2]{};
    lv_point_precise_t minute_points_[2]{};
    lv_point_precise_t second_points_[2]{};

    // Digital widgets
    lv_obj_t* digital_frame_ = nullptr;
    lv_obj_t* digital_sec_arc_ = nullptr;
    lv_obj_t* digital_sec_bar_ = nullptr;
    lv_obj_t* digital_date_label_ = nullptr;
    lv_obj_t* digital_lunar_label_ = nullptr;
    lv_obj_t* digital_time_label_ = nullptr;
    lv_obj_t* digital_sec_label_ = nullptr;
    lv_obj_t* digital_day_badge_ = nullptr;
    lv_obj_t* digital_day_label_ = nullptr;
    lv_obj_t* digital_hour_badge_ = nullptr;
    lv_obj_t* digital_hour_label_ = nullptr;
    lv_obj_t* digital_weather_label_ = nullptr;
    lv_obj_t* digital_weather_stats_label_ = nullptr;
    WeatherIconWidgets digital_weather_icon_{};

    // Lunar + Hoang Dao widgets
    lv_obj_t* lunar_ring_ = nullptr;
    lv_obj_t* lunar_solar_label_ = nullptr;
    lv_obj_t* lunar_date_label_ = nullptr;
    lv_obj_t* lunar_canchi_label_ = nullptr;
    lv_obj_t* lunar_day_badge_ = nullptr;
    lv_obj_t* lunar_day_label_ = nullptr;
    lv_obj_t* lunar_hour_badge_ = nullptr;
    lv_obj_t* lunar_hour_label_ = nullptr;
    lv_obj_t* lunar_good_hours_label_ = nullptr;

    // Weather Hero widgets
    lv_obj_t* weather_ring_ = nullptr;
    lv_obj_t* weather_time_label_ = nullptr;
    lv_obj_t* weather_date_label_ = nullptr;
    lv_obj_t* weather_divider_ = nullptr;
    lv_obj_t* weather_temp_label_ = nullptr;
    lv_obj_t* weather_detail_label_ = nullptr;
    lv_obj_t* weather_humidity_pill_ = nullptr;
    lv_obj_t* weather_humidity_label_ = nullptr;
    lv_obj_t* weather_wind_pill_ = nullptr;
    lv_obj_t* weather_wind_label_ = nullptr;
    lv_obj_t* weather_hd_pill_ = nullptr;
    lv_obj_t* weather_hd_label_ = nullptr;
    WeatherIconWidgets weather_hero_icon_{};

    // Fullscreen Emotion widgets
    lv_obj_t* emotion_glow_ = nullptr;
    lv_obj_t* emotion_time_label_ = nullptr;
    lv_obj_t* emotion_date_label_ = nullptr;
    lv_obj_t* emotion_hd_pill_ = nullptr;
    lv_obj_t* emotion_hd_label_ = nullptr;
    lv_obj_t* eye_left_ = nullptr;
    lv_obj_t* eye_right_ = nullptr;
    lv_obj_t* pupil_left_ = nullptr;
    lv_obj_t* pupil_right_ = nullptr;
    lv_obj_t* blush_left_ = nullptr;
    lv_obj_t* blush_right_ = nullptr;
    lv_obj_t* mouth_box_ = nullptr;
    lv_obj_t* shades_bridge_ = nullptr;
    lv_obj_t* emotion_acc_label_ = nullptr;

    // Wellness & Breathing Coach widgets
    lv_obj_t* wellness_chip_pill_ = nullptr;
    lv_obj_t* wellness_chip_label_ = nullptr;
    lv_obj_t* alert_card_ = nullptr;
    lv_obj_t* alert_tag_pill_ = nullptr;
    lv_obj_t* alert_tag_label_ = nullptr;
    lv_obj_t* alert_title_label_ = nullptr;
    lv_obj_t* alert_body_label_ = nullptr;
    lv_obj_t* alert_hint_label_ = nullptr;
    lv_obj_t* breath_overlay_ = nullptr;
    lv_obj_t* breath_arc_ = nullptr;
    lv_obj_t* breath_circle_ = nullptr;
    lv_obj_t* breath_phase_label_ = nullptr;
    lv_obj_t* breath_sec_label_ = nullptr;
    lv_obj_t* breath_cycle_pill_ = nullptr;
    lv_obj_t* breath_cycle_label_ = nullptr;
    lv_obj_t* breath_hint_label_ = nullptr;
    lv_obj_t* breath_stop_label_ = nullptr;
    lv_obj_t* pomodoro_overlay_ = nullptr;
    lv_obj_t* pomodoro_arc_ = nullptr;
    lv_obj_t* pomodoro_phase_label_ = nullptr;
    lv_obj_t* pomodoro_time_label_ = nullptr;
    lv_obj_t* pomodoro_meta_label_ = nullptr;
    lv_obj_t* pomodoro_hint_label_ = nullptr;
    bool chat_has_content_ = false;
    struct PendingWellnessAudio {
        enum class Stage : uint8_t {
            ChimeReady, ChimeStarting, ChimePlaying,
            VoiceReady, VoiceStarting, VoicePlaying
        };
        std::string_view chime;
        std::string_view voice;
        uint32_t dedupe_key = 0;
        Stage stage = Stage::ChimeReady;
    };
    std::deque<PendingWellnessAudio> pending_wellness_audio_;
    std::mutex pending_wellness_audio_mutex_;

    lv_timer_t* clock_timer_ = nullptr;
    std::time_t last_rendered_sec_ = 0;
    unsigned anim_tick_ = 0;
    int screen_w_ = 240;
    int screen_h_ = 240;
    bool is_landscape_ = false;
    int last_theme_key_ = -1;
    bool current_good_day_ = false;
    bool current_good_hour_ = false;
    bool time_synced_ = false;

    DashboardPage dashboard_page_ = DashboardPage::Analog;
    bool dashboard_enabled_ = true;
    bool emotion_override_active_ = false;
    bool idle_status_ = false;

    std::string current_emotion_ = "neutral";
    std::string weather_city_ = "Hồ Chí Minh";
    std::string weather_condition_ = "Chưa có dữ liệu";
    int weather_temperature_c_ = 0;
    int weather_humidity_ = 0;
    int weather_wind_kmh_ = 0;
    bool weather_available_ = false;

    bool auto_rotate_enabled_ = false;
    unsigned auto_rotate_interval_seconds_ = 20;
    unsigned auto_rotate_elapsed_ms_ = 0;

    static void AttachVietnameseFallback(Theme* theme) {
        if (theme == nullptr) {
            return;
        }
        auto* lvgl_theme = static_cast<LvglTheme*>(theme);
        if (lvgl_theme->text_font() != nullptr) {
            lvgl_theme->text_font()->SetFallback(&moji_font_vi_18);
        }
    }

    static DashboardPage ParsePage(const std::string& page, bool* ok = nullptr) {
        if (ok != nullptr) *ok = true;
        if (page == "analog") return DashboardPage::Analog;
        if (page == "digital") return DashboardPage::Digital;
        if (page == "lunar") return DashboardPage::Lunar;
        if (page == "weather") return DashboardPage::Weather;
        if (page == "emotion") return DashboardPage::Emotion;
        if (page == "assistant") return DashboardPage::Assistant;
        if (ok != nullptr) *ok = false;
        return DashboardPage::Analog;
    }

    static const char* PageName(DashboardPage page) {
        switch (page) {
            case DashboardPage::Analog: return "analog";
            case DashboardPage::Digital: return "digital";
            case DashboardPage::Lunar: return "lunar";
            case DashboardPage::Weather: return "weather";
            case DashboardPage::Emotion: return "emotion";
            case DashboardPage::Assistant: return "assistant";
        }
        return "analog";
    }

    static void SavePreferredPage(DashboardPage page) {
        if (page == DashboardPage::Assistant) {
            return;
        }
        Settings settings("moji_ui", true);
        settings.SetString("page", PageName(page));
    }

    static lv_obj_t* MakeLabel(lv_obj_t* parent, const char* text, int x, int y,
                               int width, const lv_font_t* font, lv_color_t color) {
        lv_obj_t* label = lv_label_create(parent);
        lv_label_set_text(label, text);
        lv_obj_set_width(label, width);
        lv_obj_set_style_text_align(label, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_set_style_text_font(label, font, 0);
        lv_obj_set_style_text_color(label, color, 0);
        lv_obj_align(label, LV_ALIGN_CENTER, x, y);
        return label;
    }

    static lv_obj_t* MakePill(lv_obj_t* parent, int x, int y, int w, int h,
                              int radius, lv_color_t bg) {
        lv_obj_t* pill = lv_obj_create(parent);
        lv_obj_set_size(pill, w, h);
        lv_obj_set_style_radius(pill, radius, 0);
        lv_obj_set_style_bg_color(pill, bg, 0);
        lv_obj_set_style_bg_opa(pill, LV_OPA_COVER, 0);
        lv_obj_set_style_border_width(pill, 0, 0);
        lv_obj_set_style_pad_all(pill, 0, 0);
        lv_obj_clear_flag(pill, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_align(pill, LV_ALIGN_CENTER, x, y);
        return pill;
    }

    void StylePage(lv_obj_t* page) const {
        lv_obj_set_size(page, screen_w_, screen_h_);
        lv_obj_set_style_bg_opa(page, LV_OPA_TRANSP, 0);
        lv_obj_set_style_border_width(page, 0, 0);
        lv_obj_set_style_pad_all(page, 0, 0);
        lv_obj_clear_flag(page, LV_OBJ_FLAG_SCROLLABLE);
    }

    void SetHandStyle(lv_obj_t* line, lv_color_t color, int width) const {
        lv_obj_set_size(line, screen_w_, screen_h_);
        lv_obj_set_pos(line, 0, 0);
        lv_obj_set_style_line_color(line, color, 0);
        lv_obj_set_style_line_width(line, width, 0);
        lv_obj_set_style_line_rounded(line, true, 0);
    }

    static WeatherIconWidgets CreateWeatherIcon(lv_obj_t* parent, int x, int y, int scale_pct) {
        WeatherIconWidgets w;
        auto sc = [scale_pct](int v) {
            return std::max(2, (v * scale_pct + 50) / 100);
        };
        w.root = lv_obj_create(parent);
        lv_obj_set_size(w.root, sc(36), sc(30));
        lv_obj_set_style_bg_opa(w.root, LV_OPA_TRANSP, 0);
        lv_obj_set_style_border_width(w.root, 0, 0);
        lv_obj_set_style_pad_all(w.root, 0, 0);
        lv_obj_clear_flag(w.root, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_align(w.root, LV_ALIGN_CENTER, x, y);

        w.sun = lv_obj_create(w.root);
        lv_obj_set_size(w.sun, sc(14), sc(14));
        lv_obj_set_style_radius(w.sun, LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_bg_color(w.sun, lv_color_hex(0xFBBF24), 0);
        lv_obj_set_style_border_width(w.sun, 0, 0);
        lv_obj_set_pos(w.sun, sc(2), sc(2));

        w.cloud_left = lv_obj_create(w.root);
        lv_obj_set_size(w.cloud_left, sc(12), sc(12));
        lv_obj_set_style_radius(w.cloud_left, LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_bg_color(w.cloud_left, lv_color_hex(0xE2E8F0), 0);
        lv_obj_set_style_border_width(w.cloud_left, 0, 0);
        lv_obj_set_pos(w.cloud_left, sc(8), sc(8));

        w.cloud_right = lv_obj_create(w.root);
        lv_obj_set_size(w.cloud_right, sc(10), sc(10));
        lv_obj_set_style_radius(w.cloud_right, LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_bg_color(w.cloud_right, lv_color_hex(0xE2E8F0), 0);
        lv_obj_set_style_border_width(w.cloud_right, 0, 0);
        lv_obj_set_pos(w.cloud_right, sc(18), sc(10));

        w.cloud_main = lv_obj_create(w.root);
        lv_obj_set_size(w.cloud_main, sc(26), sc(10));
        lv_obj_set_style_radius(w.cloud_main, sc(5), 0);
        lv_obj_set_style_bg_color(w.cloud_main, lv_color_hex(0xE2E8F0), 0);
        lv_obj_set_style_border_width(w.cloud_main, 0, 0);
        lv_obj_set_pos(w.cloud_main, sc(4), sc(12));

        w.drop1 = lv_obj_create(w.root);
        lv_obj_set_size(w.drop1, sc(3), sc(5));
        lv_obj_set_style_radius(w.drop1, sc(2), 0);
        lv_obj_set_style_bg_color(w.drop1, lv_color_hex(0x38BDF8), 0);
        lv_obj_set_style_border_width(w.drop1, 0, 0);
        lv_obj_set_pos(w.drop1, sc(11), sc(23));

        w.drop2 = lv_obj_create(w.root);
        lv_obj_set_size(w.drop2, sc(3), sc(5));
        lv_obj_set_style_radius(w.drop2, sc(2), 0);
        lv_obj_set_style_bg_color(w.drop2, lv_color_hex(0x38BDF8), 0);
        lv_obj_set_style_border_width(w.drop2, 0, 0);
        lv_obj_set_pos(w.drop2, sc(19), sc(23));
        return w;
    }

    static bool ContainsCi(const std::string& haystack, const char* needle) {
        const size_t nlen = std::strlen(needle);
        if (nlen == 0 || haystack.size() < nlen) return false;
        for (size_t i = 0; i <= haystack.size() - nlen; ++i) {
            bool match = true;
            for (size_t j = 0; j < nlen; ++j) {
                char a = haystack[i + j];
                char b = needle[j];
                if (a >= 'A' && a <= 'Z') a = static_cast<char>(a - 'A' + 'a');
                if (b >= 'A' && b <= 'Z') b = static_cast<char>(b - 'A' + 'a');
                if (a != b) {
                    match = false;
                    break;
                }
            }
            if (match) return true;
        }
        return false;
    }

    void UpdateWeatherIconStyle(const WeatherIconWidgets& w) const {
        if (w.root == nullptr) return;
        const bool is_rain = ContainsCi(weather_condition_, "rain") ||
                             ContainsCi(weather_condition_, "mưa") ||
                             ContainsCi(weather_condition_, "mua") ||
                             ContainsCi(weather_condition_, "storm") ||
                             ContainsCi(weather_condition_, "dông") ||
                             ContainsCi(weather_condition_, "drizzle");
        const bool is_clear = ContainsCi(weather_condition_, "sun") ||
                              ContainsCi(weather_condition_, "clear") ||
                              ContainsCi(weather_condition_, "quang") ||
                              ContainsCi(weather_condition_, "nắng") ||
                              ContainsCi(weather_condition_, "nang");
        const bool is_night = ContainsCi(weather_condition_, "night") ||
                              ContainsCi(weather_condition_, "đêm") ||
                              ContainsCi(weather_condition_, "dem");
        const bool is_overcast = ContainsCi(weather_condition_, "overcast") ||
                                 ContainsCi(weather_condition_, "u ám") ||
                                 ContainsCi(weather_condition_, "nhiều mây") ||
                                 ContainsCi(weather_condition_, "mây dày") ||
                                 ContainsCi(weather_condition_, "âm u") ||
                                 ContainsCi(weather_condition_, "sương") ||
                                 ContainsCi(weather_condition_, "fog") ||
                                 ContainsCi(weather_condition_, "mist") ||
                                 ContainsCi(weather_condition_, "chưa có dữ liệu");

        lv_obj_set_style_bg_color(w.sun, lv_color_hex(is_night ? 0xE2E8F0 : 0xFBBF24), 0);
        if (is_clear && !is_rain) {
            lv_obj_clear_flag(w.sun, LV_OBJ_FLAG_HIDDEN);
            lv_obj_add_flag(w.cloud_main, LV_OBJ_FLAG_HIDDEN);
            lv_obj_add_flag(w.cloud_left, LV_OBJ_FLAG_HIDDEN);
            lv_obj_add_flag(w.cloud_right, LV_OBJ_FLAG_HIDDEN);
            lv_obj_add_flag(w.drop1, LV_OBJ_FLAG_HIDDEN);
            lv_obj_add_flag(w.drop2, LV_OBJ_FLAG_HIDDEN);
        } else {
            if (is_overcast || is_rain) {
                lv_obj_add_flag(w.sun, LV_OBJ_FLAG_HIDDEN);
            } else {
                lv_obj_clear_flag(w.sun, LV_OBJ_FLAG_HIDDEN);
            }
            lv_obj_clear_flag(w.cloud_main, LV_OBJ_FLAG_HIDDEN);
            lv_obj_clear_flag(w.cloud_left, LV_OBJ_FLAG_HIDDEN);
            lv_obj_clear_flag(w.cloud_right, LV_OBJ_FLAG_HIDDEN);
            if (is_rain) {
                lv_obj_clear_flag(w.drop1, LV_OBJ_FLAG_HIDDEN);
                lv_obj_clear_flag(w.drop2, LV_OBJ_FLAG_HIDDEN);
            } else {
                lv_obj_add_flag(w.drop1, LV_OBJ_FLAG_HIDDEN);
                lv_obj_add_flag(w.drop2, LV_OBJ_FLAG_HIDDEN);
            }
        }
    }

    void BuildAnalogPage() {
        analog_page_ = lv_obj_create(dashboard_root_);
        StylePage(analog_page_);

        const int dial_cx = is_landscape_ ? 92 : 120;
        const int dial_cy = 120;
        const int dial_dx = is_landscape_ ? -68 : 0;
        const int ring_sz = is_landscape_ ? 196 : 226;

        analog_outer_ring_ = lv_obj_create(analog_page_);
        lv_obj_set_size(analog_outer_ring_, ring_sz, ring_sz);
        lv_obj_align(analog_outer_ring_, LV_ALIGN_CENTER, dial_dx, 0);
        lv_obj_set_style_radius(analog_outer_ring_, LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_bg_opa(analog_outer_ring_, LV_OPA_TRANSP, 0);
        lv_obj_set_style_border_color(analog_outer_ring_, lv_color_hex(0x1E293B), 0);
        lv_obj_set_style_border_width(analog_outer_ring_, 3, 0);
        lv_obj_clear_flag(analog_outer_ring_, LV_OBJ_FLAG_SCROLLABLE);

        for (int i = 0; i < 60; ++i) {
            const double ang = (static_cast<double>(i) * 6.0 - 90.0) * 0.017453292519943295;
            const bool cardinal = (i % 15 == 0);
            const bool major = (i % 5 == 0);
            const double r_in = is_landscape_
                                    ? (cardinal ? 79.0 : (major ? 83.0 : 88.0))
                                    : (cardinal ? 96.0 : (major ? 100.0 : 106.0));
            const double r_out = is_landscape_ ? 93.0 : 111.0;
            tick_points_[i][0].x = dial_cx + static_cast<int>(std::lround(std::cos(ang) * r_in));
            tick_points_[i][0].y = dial_cy + static_cast<int>(std::lround(std::sin(ang) * r_in));
            tick_points_[i][1].x = dial_cx + static_cast<int>(std::lround(std::cos(ang) * r_out));
            tick_points_[i][1].y = dial_cy + static_cast<int>(std::lround(std::sin(ang) * r_out));

            lv_obj_t* tick = lv_line_create(analog_page_);
            analog_ticks_[i] = tick;
            lv_obj_set_size(tick, screen_w_, screen_h_);
            lv_obj_set_pos(tick, 0, 0);
            lv_obj_set_style_line_color(
                tick,
                cardinal ? lv_color_hex(0x38BDF8)
                         : (major ? lv_color_hex(0xCBD5E1) : lv_color_hex(0x334155)),
                0);
            lv_obj_set_style_line_width(tick, cardinal ? 3 : (major ? 2 : 1), 0);
            lv_line_set_points(tick, tick_points_[i], 2);
        }

        const int num_r = is_landscape_ ? 69 : 85;
        analog_cardinal_labels_[0] = MakeLabel(analog_page_, "12", dial_dx, -num_r, 34, &moji_font_vi_14, lv_color_hex(0xE2E8F0));
        analog_cardinal_labels_[1] = MakeLabel(analog_page_, "3", dial_dx + num_r, 0, 24, &moji_font_vi_14, lv_color_hex(0xE2E8F0));
        analog_cardinal_labels_[2] = MakeLabel(analog_page_, "6", dial_dx, num_r, 24, &moji_font_vi_14, lv_color_hex(0xE2E8F0));
        analog_cardinal_labels_[3] = MakeLabel(analog_page_, "9", dial_dx - num_r, 0, 24, &moji_font_vi_14, lv_color_hex(0xE2E8F0));
        // The date complication occupies the six-o'clock segment on the circular face.
        if (!is_landscape_) {
            lv_obj_add_flag(analog_cardinal_labels_[2], LV_OBJ_FLAG_HIDDEN);
        }

        // Solar + Lunar date card (lower complication on circular, side card on 320x240).
        // The round 240x240 face reserves the lower dial segment for two date lines.
        // Landscape keeps its side complication layout.
        analog_date_pill_ = MakePill(
            analog_page_,
            is_landscape_ ? 86 : 0,
            is_landscape_ ? -32 : 72,
            is_landscape_ ? 128 : 154,
            is_landscape_ ? 52 : 36,
            is_landscape_ ? 14 : 13,
            lv_color_hex(0x111C31));
        analog_date_label_ = MakeLabel(
            analog_date_pill_,
            "T2 · --/--/----\nÂL --/--",
            0, 0,
            is_landscape_ ? 120 : 146,
            &moji_font_vi_14,
            lv_color_hex(0xE0F2FE));

        // Hoang Dao Day / Hour badge
        analog_hd_pill_ = MakePill(
            analog_page_,
            is_landscape_ ? 86 : 0,
            is_landscape_ ? 34 : 48,
            is_landscape_ ? 128 : 154,
            is_landscape_ ? 50 : 26,
            is_landscape_ ? 14 : 13,
            lv_color_hex(0x111C31));
        lv_obj_set_style_border_width(analog_hd_pill_, 1, 0);
        analog_hd_label_ = MakeLabel(
            analog_hd_pill_,
            "Ngày -- · Giờ --",
            0, 0,
            is_landscape_ ? 120 : 148,
            &moji_font_vi_14,
            lv_color_hex(0xFDE68A));
        lv_obj_add_flag(analog_hd_pill_, LV_OBJ_FLAG_HIDDEN);

        hour_hand_ = lv_line_create(analog_page_);
        minute_hand_ = lv_line_create(analog_page_);
        second_hand_ = lv_line_create(analog_page_);
        SetHandStyle(hour_hand_, lv_color_hex(0xF8FAFC), 6);
        SetHandStyle(minute_hand_, lv_color_hex(0x38BDF8), 4);
        SetHandStyle(second_hand_, lv_color_hex(0xF97316), 2);
        lv_line_set_points(hour_hand_, hour_points_, 2);
        lv_line_set_points(minute_hand_, minute_points_, 2);
        lv_line_set_points(second_hand_, second_points_, 2);

        analog_center_dot_ = lv_obj_create(analog_page_);
        lv_obj_set_size(analog_center_dot_, 11, 11);
        lv_obj_set_style_radius(analog_center_dot_, LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_bg_color(analog_center_dot_, lv_color_hex(0xF97316), 0);
        lv_obj_set_style_border_width(analog_center_dot_, 0, 0);
        lv_obj_align(analog_center_dot_, LV_ALIGN_CENTER, dial_dx, 0);
    }

    void BuildDigitalPage() {
        digital_page_ = lv_obj_create(dashboard_root_);
        StylePage(digital_page_);

        if (is_landscape_) {
            digital_frame_ = lv_obj_create(digital_page_);
            lv_obj_set_size(digital_frame_, 308, 228);
            lv_obj_center(digital_frame_);
            lv_obj_set_style_radius(digital_frame_, 18, 0);
            lv_obj_set_style_bg_opa(digital_frame_, LV_OPA_TRANSP, 0);
            lv_obj_set_style_border_color(digital_frame_, lv_color_hex(0x10B981), 0);
            lv_obj_set_style_border_width(digital_frame_, 2, 0);
            lv_obj_clear_flag(digital_frame_, LV_OBJ_FLAG_SCROLLABLE);

            digital_sec_bar_ = lv_bar_create(digital_page_);
            lv_obj_set_size(digital_sec_bar_, 264, 5);
            lv_obj_align(digital_sec_bar_, LV_ALIGN_CENTER, 0, 100);
            lv_bar_set_range(digital_sec_bar_, 0, 59);
            lv_bar_set_value(digital_sec_bar_, 0, LV_ANIM_OFF);
            lv_obj_set_style_bg_color(digital_sec_bar_, lv_color_hex(0x1B2A44), LV_PART_MAIN);
            lv_obj_set_style_bg_opa(digital_sec_bar_, LV_OPA_COVER, LV_PART_MAIN);
            lv_obj_set_style_bg_color(digital_sec_bar_, lv_color_hex(0xFBBF24), LV_PART_INDICATOR);
            lv_obj_set_style_bg_opa(digital_sec_bar_, LV_OPA_COVER, LV_PART_INDICATOR);
            lv_obj_set_style_radius(digital_sec_bar_, 3, LV_PART_MAIN);
            lv_obj_set_style_radius(digital_sec_bar_, 3, LV_PART_INDICATOR);

            digital_date_label_ = MakeLabel(digital_page_, "Đang đồng bộ giờ...", 0, -82, 286,
                                            &moji_font_vi_18, lv_color_hex(0xE0F2FE));
            digital_lunar_label_ = MakeLabel(digital_page_, "ÂL --/-- · --", 0, -54, 286,
                                             &moji_font_vi_14, lv_color_hex(0xFDE68A));
            digital_time_label_ = MakeLabel(digital_page_, "--:--", -20, -12, 168,
                                            &moji_font_vi_50, lv_color_hex(0xFFFFFF));
            digital_sec_label_ = MakeLabel(digital_page_, "00", 72, -6, 44,
                                           &moji_font_vi_24, lv_color_hex(0x34D399));

            digital_day_badge_ = MakePill(digital_page_, -76, 42, 138, 28, 14, lv_color_hex(0x065F46));
            lv_obj_set_style_border_width(digital_day_badge_, 1, 0);
            digital_day_label_ = MakeLabel(digital_day_badge_, "NGÀY --", 0, 0, 132,
                                           &moji_font_vi_14, lv_color_hex(0x6EE7B7));
            lv_obj_add_flag(digital_day_badge_, LV_OBJ_FLAG_HIDDEN);

            digital_hour_badge_ = MakePill(digital_page_, 74, 42, 148, 28, 14, lv_color_hex(0x78350F));
            lv_obj_set_style_border_width(digital_hour_badge_, 1, 0);
            digital_hour_label_ = MakeLabel(digital_hour_badge_, "Giờ --", 0, 0, 140,
                                            &moji_font_vi_14, lv_color_hex(0xFDE68A));
            lv_obj_add_flag(digital_hour_badge_, LV_OBJ_FLAG_HIDDEN);

            digital_weather_label_ = MakeLabel(digital_page_, "--°C · Hồ Chí Minh", 28, 58, 210,
                                               &moji_font_vi_14, lv_color_hex(0xE0F2FE));
            digital_weather_icon_ = CreateWeatherIcon(digital_page_, -116, 58, 112);
            digital_weather_stats_label_ = MakeLabel(
                digital_page_, "Ẩm --% · Gió -- km/h", 0, 86, 278,
                &moji_font_vi_14, lv_color_hex(0xCBD5E1));
            return;
        }

        digital_sec_arc_ = lv_arc_create(digital_page_);
        lv_obj_set_size(digital_sec_arc_, 230, 230);
        lv_obj_center(digital_sec_arc_);
        lv_arc_set_range(digital_sec_arc_, 0, 59);
        lv_arc_set_bg_angles(digital_sec_arc_, 0, 360);
        lv_arc_set_rotation(digital_sec_arc_, 270);
        lv_arc_set_value(digital_sec_arc_, 0);
        lv_obj_remove_style(digital_sec_arc_, nullptr, LV_PART_KNOB);
        lv_obj_clear_flag(digital_sec_arc_, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_style_arc_width(digital_sec_arc_, 4, LV_PART_MAIN);
        lv_obj_set_style_arc_width(digital_sec_arc_, 4, LV_PART_INDICATOR);
        lv_obj_set_style_arc_color(digital_sec_arc_, lv_color_hex(0x1B2A44), LV_PART_MAIN);
        lv_obj_set_style_arc_color(digital_sec_arc_, lv_color_hex(0xFBBF24), LV_PART_INDICATOR);

        // Weather summary at the top, large time in the center, date and lunar date below.
        digital_weather_label_ = MakeLabel(
            digital_page_, "--°C", 30, -84, 96,
            &moji_font_vi_14, lv_color_hex(0xE0F2FE));
        digital_weather_icon_ = CreateWeatherIcon(digital_page_, -45, -84, 86);
        digital_weather_stats_label_ = MakeLabel(
            digital_page_, "Ẩm --% · Gió -- km/h", 0, -59, 190,
            &moji_font_vi_14, lv_color_hex(0xCBD5E1));

        digital_time_label_ = MakeLabel(digital_page_, "--:--", -16, -4, 154,
                                        &moji_font_vi_50, lv_color_hex(0xFFFFFF));
        digital_sec_label_ = MakeLabel(digital_page_, "00", 72, 2, 36,
                                       &moji_font_vi_24, lv_color_hex(0x34D399));

        digital_date_label_ = MakeLabel(
            digital_page_, "Thứ -- · --/--/----", 0, 48, 196,
            &moji_font_vi_14, lv_color_hex(0xE0F2FE));
        digital_lunar_label_ = MakeLabel(
            digital_page_, "ÂL --/-- · --", 0, 72, 194,
            &moji_font_vi_14, lv_color_hex(0xFDE68A));

        digital_day_badge_ = MakePill(digital_page_, 0, 28, 184, 26, 13, lv_color_hex(0x065F46));
        lv_obj_set_style_border_width(digital_day_badge_, 1, 0);
        digital_day_label_ = MakeLabel(digital_day_badge_, "NGÀY --", 0, 0, 176,
                                       &moji_font_vi_14, lv_color_hex(0x6EE7B7));
        lv_obj_add_flag(digital_day_badge_, LV_OBJ_FLAG_HIDDEN);

        digital_hour_badge_ = MakePill(digital_page_, 0, 60, 174, 24, 12, lv_color_hex(0x78350F));
        lv_obj_set_style_border_width(digital_hour_badge_, 1, 0);
        digital_hour_label_ = MakeLabel(digital_hour_badge_, "Giờ --", 0, 0, 166,
                                        &moji_font_vi_14, lv_color_hex(0xFDE68A));
        lv_obj_add_flag(digital_hour_badge_, LV_OBJ_FLAG_HIDDEN);

        // The portrait digital layout creates its weather widgets above the clock.
        // Keep only the landscape-specific weather row here.
    }

    void BuildLunarPage() {
        lunar_page_ = lv_obj_create(dashboard_root_);
        StylePage(lunar_page_);

        lunar_ring_ = lv_obj_create(lunar_page_);
        lv_obj_set_size(lunar_ring_, is_landscape_ ? 308 : 226, is_landscape_ ? 228 : 226);
        lv_obj_center(lunar_ring_);
        lv_obj_set_style_radius(lunar_ring_, is_landscape_ ? 18 : LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_bg_opa(lunar_ring_, LV_OPA_TRANSP, 0);
        lv_obj_set_style_border_color(lunar_ring_, lv_color_hex(0x10B981), 0);
        lv_obj_set_style_border_width(lunar_ring_, 2, 0);
        lv_obj_clear_flag(lunar_ring_, LV_OBJ_FLAG_SCROLLABLE);

        lunar_solar_label_ = MakeLabel(
            lunar_page_, "--:-- · Chờ NTP",
            0, is_landscape_ ? -84 : -76, is_landscape_ ? 286 : 184,
            &moji_font_vi_14, lv_color_hex(0xE0F2FE));
        lunar_date_label_ = MakeLabel(
            lunar_page_, "ÂL --/--",
            0, is_landscape_ ? -54 : -48, is_landscape_ ? 280 : 200,
            &moji_font_vi_24, lv_color_hex(0xFDE68A));
        lunar_canchi_label_ = MakeLabel(
            lunar_page_, "Ngày -- · --",
            0, is_landscape_ ? -24 : -22, is_landscape_ ? 290 : 208,
            &moji_font_vi_14, lv_color_hex(0xE0F2FE));

        lunar_day_badge_ = MakePill(
            lunar_page_, 0, is_landscape_ ? 6 : 4, is_landscape_ ? 256 : 182, 26, 13,
            lv_color_hex(0x065F46));
        lv_obj_set_style_border_width(lunar_day_badge_, 1, 0);
        lunar_day_label_ = MakeLabel(
            lunar_day_badge_, "NGÀY --", 0, 0, is_landscape_ ? 244 : 174,
            &moji_font_vi_14, lv_color_hex(0x6EE7B7));
        lv_obj_add_flag(lunar_day_badge_, LV_OBJ_FLAG_HIDDEN);

        lunar_hour_badge_ = MakePill(
            lunar_page_, 0, is_landscape_ ? 38 : 34, is_landscape_ ? 256 : 196, 25, 12,
            lv_color_hex(0x78350F));
        lv_obj_set_style_border_width(lunar_hour_badge_, 1, 0);
        lunar_hour_label_ = MakeLabel(
            lunar_hour_badge_, "Giờ --", 0, 0, is_landscape_ ? 244 : 188,
            &moji_font_vi_14, lv_color_hex(0xFDE68A));
        lv_obj_add_flag(lunar_hour_badge_, LV_OBJ_FLAG_HIDDEN);

        // Keep the full daily good-hour schedule; only the current-hour verdict is implicit.
        lunar_good_hours_label_ = MakeLabel(
            lunar_page_, "--", 0, is_landscape_ ? 44 : 42, is_landscape_ ? 290 : 202,
            &moji_font_vi_14, lv_color_hex(0xE2E8F0));
    }

    void BuildWeatherPage() {
        weather_page_ = lv_obj_create(dashboard_root_);
        StylePage(weather_page_);

        weather_ring_ = lv_obj_create(weather_page_);
        lv_obj_set_size(weather_ring_, is_landscape_ ? 308 : 226, is_landscape_ ? 228 : 226);
        lv_obj_center(weather_ring_);
        lv_obj_set_style_radius(weather_ring_, is_landscape_ ? 18 : LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_bg_opa(weather_ring_, LV_OPA_TRANSP, 0);
        lv_obj_set_style_border_color(weather_ring_, lv_color_hex(0x10B981), 0);
        lv_obj_set_style_border_width(weather_ring_, 2, 0);
        lv_obj_clear_flag(weather_ring_, LV_OBJ_FLAG_SCROLLABLE);

        weather_time_label_ = MakeLabel(
            weather_page_, "--:--", 0, -82, is_landscape_ ? 220 : 160,
            &moji_font_vi_32, lv_color_hex(0xFFFFFF));
        weather_date_label_ = MakeLabel(
            weather_page_, "Thứ -- · --/--/----\nÂL --/--", 0, -50,
            is_landscape_ ? 270 : 192,
            &moji_font_vi_14, lv_color_hex(0xE0F2FE));

        weather_divider_ = MakePill(weather_page_, 0, -22, is_landscape_ ? 250 : 174, 1, 0,
                                    lv_color_hex(0x1E4E5A));

        weather_hero_icon_ = CreateWeatherIcon(
            weather_page_, is_landscape_ ? -56 : -48, is_landscape_ ? 10 : 7,
            is_landscape_ ? 155 : 132);
        weather_temp_label_ = MakeLabel(
            weather_page_, "--°C", is_landscape_ ? 38 : 32, is_landscape_ ? 8 : 4,
            is_landscape_ ? 140 : 118, &moji_font_vi_44, lv_color_hex(0xFFFFFF));

        weather_detail_label_ = MakeLabel(
            weather_page_, "Hồ Chí Minh · Chưa có dữ liệu",
            0, is_landscape_ ? 48 : 43, is_landscape_ ? 288 : 206,
            &moji_font_vi_14, lv_color_hex(0xE0F2FE));

        weather_humidity_pill_ = MakePill(
            weather_page_, is_landscape_ ? -66 : -41, is_landscape_ ? 82 : 72,
            is_landscape_ ? 116 : 82, is_landscape_ ? 25 : 22,
            is_landscape_ ? 12 : 11, lv_color_hex(0x0E3A47));
        weather_humidity_label_ = MakeLabel(
            weather_humidity_pill_, "Ẩm --%", 0, 0, is_landscape_ ? 108 : 76,
            &moji_font_vi_14, lv_color_hex(0xA7F3D0));

        weather_wind_pill_ = MakePill(
            weather_page_, is_landscape_ ? 66 : 41, is_landscape_ ? 82 : 72,
            is_landscape_ ? 116 : 82, is_landscape_ ? 25 : 22,
            is_landscape_ ? 12 : 11, lv_color_hex(0x0E3A47));
        weather_wind_label_ = MakeLabel(
            weather_wind_pill_, "Gió --", 0, 0, is_landscape_ ? 108 : 76,
            &moji_font_vi_14, lv_color_hex(0xA7F3D0));

        weather_hd_pill_ = MakePill(
            weather_page_, 0, is_landscape_ ? 82 : 74, is_landscape_ ? 250 : 174, 26, 13,
            lv_color_hex(0x78350F));
        lv_obj_set_style_border_width(weather_hd_pill_, 1, 0);
        weather_hd_label_ = MakeLabel(
            weather_hd_pill_, "Ngày -- · Giờ --", 0, 0, is_landscape_ ? 240 : 166,
            &moji_font_vi_14, lv_color_hex(0xFDE68A));
        lv_obj_add_flag(weather_hd_pill_, LV_OBJ_FLAG_HIDDEN);
    }

    void BuildEmotionPage() {
        emotion_page_ = lv_obj_create(dashboard_root_);
        StylePage(emotion_page_);

        const int eye_dx = is_landscape_ ? 56 : 44;
        const int blush_dx = is_landscape_ ? 76 : 60;
        const int acc_dx = is_landscape_ ? 80 : 64;

        emotion_glow_ = MakePill(
            emotion_page_, 0, 0, is_landscape_ ? 264 : 196, is_landscape_ ? 192 : 196,
            is_landscape_ ? 48 : LV_RADIUS_CIRCLE, lv_color_hex(0x0B1628));

        emotion_time_label_ = MakeLabel(
            emotion_page_, "--:--", 0, -86, is_landscape_ ? 220 : 140,
            &moji_font_vi_18, lv_color_hex(0xFFFFFF));
        emotion_date_label_ = MakeLabel(
            emotion_page_, "Thứ -- · --/--/----\nÂL --/--", 0, -58,
            is_landscape_ ? 270 : 184,
            &moji_font_vi_14, lv_color_hex(0xE0F2FE));

        eye_left_ = MakePill(emotion_page_, -eye_dx, -4, 46, 56, 20, lv_color_hex(0x38BDF8));
        eye_right_ = MakePill(emotion_page_, eye_dx, -4, 46, 56, 20, lv_color_hex(0x38BDF8));

        pupil_left_ = MakePill(eye_left_, 8, -10, 12, 12, LV_RADIUS_CIRCLE, lv_color_hex(0xFFFFFF));
        pupil_right_ = MakePill(eye_right_, 8, -10, 12, 12, LV_RADIUS_CIRCLE, lv_color_hex(0xFFFFFF));

        shades_bridge_ = MakePill(emotion_page_, 0, -12, is_landscape_ ? 58 : 34, 7, 3,
                                  lv_color_hex(0xA78BFA));
        lv_obj_add_flag(shades_bridge_, LV_OBJ_FLAG_HIDDEN);

        blush_left_ = MakePill(emotion_page_, -blush_dx, 22, 22, 10, LV_RADIUS_CIRCLE, lv_color_hex(0xF472B6));
        blush_right_ = MakePill(emotion_page_, blush_dx, 22, 22, 10, LV_RADIUS_CIRCLE, lv_color_hex(0xF472B6));
        lv_obj_set_style_bg_opa(blush_left_, LV_OPA_50, 0);
        lv_obj_set_style_bg_opa(blush_right_, LV_OPA_50, 0);

        mouth_box_ = MakePill(emotion_page_, 0, 34, 30, 8, 4, lv_color_hex(0x38BDF8));
        emotion_acc_label_ = MakeLabel(emotion_page_, "", acc_dx, -44, 52,
                                       &moji_font_vi_18, lv_color_hex(0xFDE68A));

        emotion_hd_pill_ = MakePill(
            emotion_page_, 0, is_landscape_ ? 80 : 76, is_landscape_ ? 256 : 178, 26, 13,
            lv_color_hex(0x78350F));
        lv_obj_set_style_border_width(emotion_hd_pill_, 1, 0);
        emotion_hd_label_ = MakeLabel(
            emotion_hd_pill_, "Ngày -- · Giờ --", 0, 0, is_landscape_ ? 244 : 170,
            &moji_font_vi_14, lv_color_hex(0xFDE68A));
        lv_obj_add_flag(emotion_hd_pill_, LV_OBJ_FLAG_HIDDEN);
    }

    void ApplyHoangDaoTheme(bool good_day, bool good_hour, bool synced) {
        const int key = synced ? ((good_day ? 2 : 0) | (good_hour ? 1 : 0)) : 4;
        if (key == last_theme_key_) return;
        last_theme_key_ = key;

        const auto pal = BuildPalette(good_day, good_hour, synced);
        const lv_color_t badge_bg = lv_color_hex(good_hour ? pal.hour_badge_bg : pal.day_badge_bg);
        const lv_color_t badge_border = lv_color_hex(good_hour ? pal.hour_hand : pal.ring);
        const lv_color_t badge_text = lv_color_hex(good_hour ? pal.hour_badge_text : pal.day_badge_text);

        // Background gradient controlled by Day (Hoang Dao = fresh teal, Hac Dao = muted gray)
        lv_obj_set_style_bg_color(dashboard_root_, lv_color_hex(pal.bg_inner), 0);
        lv_obj_set_style_bg_grad_color(dashboard_root_, lv_color_hex(pal.bg_outer), 0);
        lv_obj_set_style_bg_grad_dir(dashboard_root_, LV_GRAD_DIR_VER, 0);

        // Analog page
        lv_obj_set_style_border_color(analog_outer_ring_, lv_color_hex(pal.ring), 0);
        for (int i = 0; i < 60; ++i) {
            const bool cardinal = (i % 15 == 0);
            const bool major = (i % 5 == 0);
            lv_obj_set_style_line_color(
                analog_ticks_[i],
                lv_color_hex(cardinal ? pal.tick_card : (major ? pal.tick_major : pal.tick_minor)),
                0);
        }
        for (int i = 0; i < 4; ++i) {
            lv_obj_set_style_text_color(analog_cardinal_labels_[i], lv_color_hex(pal.date_text), 0);
        }
        lv_obj_set_style_bg_color(analog_date_pill_, lv_color_hex(pal.pill_bg), 0);
        lv_obj_set_style_text_color(analog_date_label_, lv_color_hex(pal.date_text), 0);
        lv_obj_set_style_bg_color(analog_hd_pill_, badge_bg, 0);
        lv_obj_set_style_border_color(analog_hd_pill_, badge_border, 0);
        lv_obj_set_style_text_color(analog_hd_label_, badge_text, 0);
        lv_obj_set_style_line_color(hour_hand_, lv_color_hex(pal.hour_hand), 0);
        lv_obj_set_style_line_color(minute_hand_, lv_color_hex(pal.min_hand), 0);
        lv_obj_set_style_line_color(second_hand_, lv_color_hex(pal.sec_hand), 0);
        lv_obj_set_style_bg_color(analog_center_dot_, lv_color_hex(pal.sec_hand), 0);

        // Digital page
        if (digital_sec_arc_ != nullptr) {
            lv_obj_set_style_arc_color(digital_sec_arc_, lv_color_hex(pal.tick_minor), LV_PART_MAIN);
            lv_obj_set_style_arc_color(digital_sec_arc_, lv_color_hex(pal.arc), LV_PART_INDICATOR);
        }
        if (digital_frame_ != nullptr) {
            lv_obj_set_style_border_color(digital_frame_, lv_color_hex(pal.ring), 0);
        }
        if (digital_sec_bar_ != nullptr) {
            lv_obj_set_style_bg_color(digital_sec_bar_, lv_color_hex(pal.tick_minor), LV_PART_MAIN);
            lv_obj_set_style_bg_color(digital_sec_bar_, lv_color_hex(pal.arc), LV_PART_INDICATOR);
        }
        lv_obj_set_style_text_color(digital_date_label_, lv_color_hex(pal.date_text), 0);
        lv_obj_set_style_text_color(digital_lunar_label_, lv_color_hex(pal.lunar_text), 0);
        lv_obj_set_style_text_color(digital_time_label_, lv_color_hex(pal.time_text), 0);
        lv_obj_set_style_text_color(digital_sec_label_, lv_color_hex(pal.sec_text), 0);
        lv_obj_set_style_bg_color(digital_day_badge_, lv_color_hex(pal.day_badge_bg), 0);
        lv_obj_set_style_border_color(digital_day_badge_, lv_color_hex(pal.ring), 0);
        lv_obj_set_style_text_color(digital_day_label_, lv_color_hex(pal.day_badge_text), 0);
        lv_obj_set_style_bg_color(digital_hour_badge_, lv_color_hex(pal.hour_badge_bg), 0);
        lv_obj_set_style_border_color(digital_hour_badge_, lv_color_hex(pal.hour_hand), 0);
        lv_obj_set_style_text_color(digital_hour_label_, lv_color_hex(pal.hour_badge_text), 0);
        lv_obj_set_style_text_color(digital_weather_label_, lv_color_hex(pal.date_text), 0);
        if (digital_weather_stats_label_ != nullptr) {
            lv_obj_set_style_text_color(digital_weather_stats_label_, lv_color_hex(pal.lunar_text), 0);
        }

        // Lunar page
        lv_obj_set_style_border_color(lunar_ring_, lv_color_hex(pal.ring), 0);
        lv_obj_set_style_text_color(lunar_solar_label_, lv_color_hex(pal.date_text), 0);
        lv_obj_set_style_text_color(lunar_date_label_, lv_color_hex(pal.lunar_text), 0);
        lv_obj_set_style_text_color(lunar_canchi_label_, lv_color_hex(pal.date_text), 0);
        lv_obj_set_style_bg_color(lunar_day_badge_, lv_color_hex(pal.day_badge_bg), 0);
        lv_obj_set_style_border_color(lunar_day_badge_, lv_color_hex(pal.ring), 0);
        lv_obj_set_style_text_color(lunar_day_label_, lv_color_hex(pal.day_badge_text), 0);
        lv_obj_set_style_bg_color(lunar_hour_badge_, lv_color_hex(pal.hour_badge_bg), 0);
        lv_obj_set_style_border_color(lunar_hour_badge_, lv_color_hex(pal.hour_hand), 0);
        lv_obj_set_style_text_color(lunar_hour_label_, lv_color_hex(pal.hour_badge_text), 0);
        lv_obj_set_style_text_color(lunar_good_hours_label_, lv_color_hex(pal.date_text), 0);

        // Weather page
        lv_obj_set_style_border_color(weather_ring_, lv_color_hex(pal.ring), 0);
        lv_obj_set_style_text_color(weather_time_label_, lv_color_hex(pal.time_text), 0);
        lv_obj_set_style_text_color(weather_date_label_, lv_color_hex(pal.date_text), 0);
        lv_obj_set_style_bg_color(weather_divider_, lv_color_hex(pal.tick_minor), 0);
        lv_obj_set_style_text_color(weather_detail_label_, lv_color_hex(pal.date_text), 0);
        lv_obj_set_style_bg_color(weather_humidity_pill_, lv_color_hex(pal.pill_bg), 0);
        lv_obj_set_style_bg_color(weather_wind_pill_, lv_color_hex(pal.pill_bg), 0);
        lv_obj_set_style_border_color(weather_humidity_pill_, lv_color_hex(pal.ring), 0);
        lv_obj_set_style_border_color(weather_wind_pill_, lv_color_hex(pal.ring), 0);
        lv_obj_set_style_text_color(weather_humidity_label_, lv_color_hex(pal.date_text), 0);
        lv_obj_set_style_text_color(weather_wind_label_, lv_color_hex(pal.date_text), 0);
        lv_obj_set_style_bg_color(weather_hd_pill_, badge_bg, 0);
        lv_obj_set_style_border_color(weather_hd_pill_, badge_border, 0);
        lv_obj_set_style_text_color(weather_hd_label_, badge_text, 0);

        // Emotion page
        lv_obj_set_style_text_color(emotion_time_label_, lv_color_hex(pal.time_text), 0);
        lv_obj_set_style_text_color(emotion_date_label_, lv_color_hex(pal.date_text), 0);
        lv_obj_set_style_bg_color(emotion_hd_pill_, badge_bg, 0);
        lv_obj_set_style_border_color(emotion_hd_pill_, badge_border, 0);
        lv_obj_set_style_text_color(emotion_hd_label_, badge_text, 0);
    }

    void BuildWellnessWidgets() {
        // Subtle Snooze / imminent Break chip
        wellness_chip_pill_ = MakePill(
            dashboard_root_, 0, is_landscape_ ? 104 : 102,
            is_landscape_ ? 92 : 76, 18, 9, lv_color_hex(0x0F172A));
        lv_obj_set_style_border_width(wellness_chip_pill_, 1, 0);
        lv_obj_set_style_border_color(wellness_chip_pill_, lv_color_hex(0xF97316), 0);
        wellness_chip_label_ = MakeLabel(
            wellness_chip_pill_, "", 0, 0, is_landscape_ ? 86 : 70,
            &moji_font_vi_14, lv_color_hex(0xFDE68A));
        lv_obj_add_flag(wellness_chip_pill_, LV_OBJ_FLAG_HIDDEN);

        // Wellness Alert Card Overlay
        const int card_w = is_landscape_ ? 276 : 196;
        const int card_h = is_landscape_ ? 164 : 154;
        alert_card_ = lv_obj_create(lv_screen_active());
        lv_obj_set_size(alert_card_, card_w, card_h);
        lv_obj_center(alert_card_);
        lv_obj_set_style_radius(alert_card_, 20, 0);
        lv_obj_set_style_bg_color(alert_card_, lv_color_hex(0x091322), 0);
        lv_obj_set_style_bg_opa(alert_card_, LV_OPA_90, 0);
        lv_obj_set_style_border_width(alert_card_, 2, 0);
        lv_obj_set_style_border_color(alert_card_, lv_color_hex(0xF97316), 0);
        lv_obj_set_style_pad_all(alert_card_, 0, 0);
        lv_obj_clear_flag(alert_card_, LV_OBJ_FLAG_SCROLLABLE);

        alert_tag_pill_ = MakePill(alert_card_, 0, -52, 134, 22, 11, lv_color_hex(0x7C2D12));
        alert_tag_label_ = MakeLabel(alert_tag_pill_, "NGHỈ NGƠI", 0, 0, 126,
                                     &moji_font_vi_14, lv_color_hex(0xFED7AA));
        alert_title_label_ = MakeLabel(alert_card_, "", 0, -18, card_w - 20,
                                       &moji_font_vi_18, lv_color_hex(0xFFFFFF));
        alert_body_label_ = MakeLabel(alert_card_, "", 0, 16, card_w - 22,
                                      &moji_font_vi_14, lv_color_hex(0xCBD5E1));
        lv_label_set_long_mode(alert_body_label_, LV_LABEL_LONG_WRAP);
        alert_hint_label_ = MakeLabel(alert_card_, "", 0, 56, card_w - 18,
                                      &moji_font_vi_14, lv_color_hex(0xFDE68A));
        lv_obj_add_flag(alert_card_, LV_OBJ_FLAG_HIDDEN);

        // Fullscreen Breathing Coach (4-4-6-2)
        breath_overlay_ = lv_obj_create(lv_screen_active());
        lv_obj_set_size(breath_overlay_, screen_w_, screen_h_);
        lv_obj_center(breath_overlay_);
        lv_obj_set_style_radius(breath_overlay_, is_landscape_ ? 0 : 120, 0);
        lv_obj_set_style_bg_color(breath_overlay_, lv_color_hex(0x071524), 0);
        lv_obj_set_style_bg_grad_color(breath_overlay_, lv_color_hex(0x030811), 0);
        lv_obj_set_style_bg_grad_dir(breath_overlay_, LV_GRAD_DIR_VER, 0);
        lv_obj_set_style_bg_opa(breath_overlay_, LV_OPA_COVER, 0);
        lv_obj_set_style_border_width(breath_overlay_, 0, 0);
        lv_obj_set_style_pad_all(breath_overlay_, 0, 0);
        lv_obj_clear_flag(breath_overlay_, LV_OBJ_FLAG_SCROLLABLE);

        const int orb_dx = is_landscape_ ? -62 : 0;
        const int arc_sz = is_landscape_ ? 196 : 224;

        breath_arc_ = lv_arc_create(breath_overlay_);
        lv_obj_set_size(breath_arc_, arc_sz, arc_sz);
        lv_obj_align(breath_arc_, LV_ALIGN_CENTER, orb_dx, 0);
        lv_arc_set_range(breath_arc_, 0, 1000);
        lv_arc_set_bg_angles(breath_arc_, 0, 360);
        lv_arc_set_rotation(breath_arc_, 270);
        lv_arc_set_value(breath_arc_, 0);
        lv_obj_remove_style(breath_arc_, nullptr, LV_PART_KNOB);
        lv_obj_clear_flag(breath_arc_, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_style_arc_width(breath_arc_, 5, LV_PART_MAIN);
        lv_obj_set_style_arc_width(breath_arc_, 5, LV_PART_INDICATOR);
        lv_obj_set_style_arc_color(breath_arc_, lv_color_hex(0x13263A), LV_PART_MAIN);
        lv_obj_set_style_arc_color(breath_arc_, lv_color_hex(0x34D399), LV_PART_INDICATOR);

        breath_circle_ = MakePill(breath_overlay_, orb_dx, 0, 64, 64, LV_RADIUS_CIRCLE,
                                  lv_color_hex(0x0D3B36));
        lv_obj_set_style_border_width(breath_circle_, 2, 0);
        lv_obj_set_style_border_color(breath_circle_, lv_color_hex(0x34D399), 0);

        breath_phase_label_ = MakeLabel(breath_overlay_, "HÍT VÀO", orb_dx, -10,
                                        124, &moji_font_vi_18, lv_color_hex(0xFFFFFF));
        breath_sec_label_ = MakeLabel(breath_overlay_, "4s", orb_dx, 14,
                                      64, &moji_font_vi_24, lv_color_hex(0xFDE68A));

        breath_cycle_pill_ = MakePill(
            breath_overlay_, is_landscape_ ? 84 : 0, is_landscape_ ? -48 : -78,
            is_landscape_ ? 142 : 154, is_landscape_ ? 26 : 22, 13,
            lv_color_hex(0x102438));
        breath_cycle_label_ = MakeLabel(
            breath_cycle_pill_, "Chu kỳ 1/5", 0, 0,
            is_landscape_ ? 134 : 146, &moji_font_vi_14, lv_color_hex(0xE0F2FE));

        breath_hint_label_ = MakeLabel(
            breath_overlay_, "Hít sâu chậm qua mũi",
            is_landscape_ ? 84 : 0, is_landscape_ ? 8 : 68,
            is_landscape_ ? 144 : 186, &moji_font_vi_14, lv_color_hex(0xCBD5E1));
        lv_label_set_long_mode(breath_hint_label_, LV_LABEL_LONG_WRAP);

        breath_stop_label_ = MakeLabel(
            breath_overlay_, is_landscape_ ? "Nhấn BOOT để dừng" : "BOOT: Dừng",
            is_landscape_ ? 84 : 0, is_landscape_ ? 72 : 90,
            is_landscape_ ? 144 : 176, &moji_font_vi_14, lv_color_hex(0x94A3B8));

        lv_obj_add_flag(breath_overlay_, LV_OBJ_FLAG_HIDDEN);

        // Pomodoro Focus overlay. No audio device or codec is accessed here.
        pomodoro_overlay_ = lv_obj_create(lv_screen_active());
        lv_obj_set_size(pomodoro_overlay_, screen_w_, screen_h_);
        lv_obj_center(pomodoro_overlay_);
        lv_obj_set_style_radius(pomodoro_overlay_, is_landscape_ ? 0 : 120, 0);
        lv_obj_set_style_bg_color(pomodoro_overlay_, lv_color_hex(0x071426), 0);
        lv_obj_set_style_bg_grad_color(pomodoro_overlay_, lv_color_hex(0x030811), 0);
        lv_obj_set_style_bg_grad_dir(pomodoro_overlay_, LV_GRAD_DIR_VER, 0);
        lv_obj_set_style_bg_opa(pomodoro_overlay_, LV_OPA_COVER, 0);
        lv_obj_set_style_border_width(pomodoro_overlay_, 0, 0);
        lv_obj_set_style_pad_all(pomodoro_overlay_, 0, 0);
        lv_obj_clear_flag(pomodoro_overlay_, LV_OBJ_FLAG_SCROLLABLE);

        pomodoro_arc_ = lv_arc_create(pomodoro_overlay_);
        const int pomo_arc_size = is_landscape_ ? 204 : 222;
        lv_obj_set_size(pomodoro_arc_, pomo_arc_size, pomo_arc_size);
        lv_obj_center(pomodoro_arc_);
        lv_arc_set_range(pomodoro_arc_, 0, 1000);
        lv_arc_set_bg_angles(pomodoro_arc_, 0, 360);
        lv_arc_set_rotation(pomodoro_arc_, 270);
        lv_arc_set_value(pomodoro_arc_, 0);
        lv_obj_remove_style(pomodoro_arc_, nullptr, LV_PART_KNOB);
        lv_obj_clear_flag(pomodoro_arc_, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_style_arc_width(pomodoro_arc_, 6, LV_PART_MAIN);
        lv_obj_set_style_arc_width(pomodoro_arc_, 6, LV_PART_INDICATOR);
        lv_obj_set_style_arc_color(pomodoro_arc_, lv_color_hex(0x1E293B), LV_PART_MAIN);
        lv_obj_set_style_arc_color(pomodoro_arc_, lv_color_hex(0x3B82F6), LV_PART_INDICATOR);

        pomodoro_phase_label_ = MakeLabel(
            pomodoro_overlay_, "TẬP TRUNG", 0, -58,
            is_landscape_ ? 280 : 192, &moji_font_vi_18, lv_color_hex(0xE0F2FE));
        pomodoro_time_label_ = MakeLabel(
            pomodoro_overlay_, "25:00", 0, -8,
            is_landscape_ ? 250 : 190, &moji_font_vi_50, lv_color_hex(0xFFFFFF));
        pomodoro_meta_label_ = MakeLabel(
            pomodoro_overlay_, "Phiên 1/4", 0, 43,
            is_landscape_ ? 280 : 190, &moji_font_vi_14, lv_color_hex(0xFDE68A));
        pomodoro_hint_label_ = MakeLabel(
            pomodoro_overlay_, "BOOT xác nhận khi hết giờ", 0, 76,
            is_landscape_ ? 300 : 196, &moji_font_vi_14, lv_color_hex(0xCBD5E1));
        lv_label_set_long_mode(pomodoro_hint_label_, LV_LABEL_LONG_WRAP);
        lv_obj_add_flag(pomodoro_overlay_, LV_OBJ_FLAG_HIDDEN);
    }

    void UpdateAlertOverlayUi() {
        if (alert_card_ == nullptr) return;
        const auto alert = moji_wellness::WellnessManager::GetInstance().GetActiveAlert();
        if (!alert.active) {
            lv_obj_add_flag(alert_card_, LV_OBJ_FLAG_HIDDEN);
            return;
        }
        lv_color_t accent = lv_color_hex(alert.accent_hex);
        lv_obj_set_style_border_color(alert_card_, accent, 0);
        lv_obj_set_style_bg_color(alert_tag_pill_, accent, 0);
        lv_obj_set_style_text_color(alert_tag_label_, lv_color_hex(0x06101C), 0);
        lv_label_set_text(alert_tag_label_, alert.tag.c_str());
        lv_label_set_text(alert_title_label_, alert.title.c_str());
        lv_label_set_text(alert_body_label_, alert.body.c_str());
        lv_label_set_text(alert_hint_label_, alert.hint.c_str());
        lv_obj_clear_flag(alert_card_, LV_OBJ_FLAG_HIDDEN);
        lv_obj_move_foreground(alert_card_);
        if (low_battery_popup_ != nullptr) {
            lv_obj_move_foreground(low_battery_popup_);
        }
    }

    void UpdateBreathingOverlayUi() {
        if (breath_overlay_ == nullptr) return;
        const auto s = moji_wellness::WellnessManager::GetInstance().GetBreathingSnapshot();
        if (!s.active) {
            lv_obj_add_flag(breath_overlay_, LV_OBJ_FLAG_HIDDEN);
            return;
        }
        const int prog = (s.phase_duration_ms > 0)
                             ? std::clamp((s.phase_elapsed_ms * 1000) / s.phase_duration_ms, 0, 1000)
                             : 1000;
        int orb_sz = 56;
        if (s.phase == moji_wellness::BreathPhase::Inhale) {
            orb_sz = 56 + (70 * prog) / 1000;
        } else if (s.phase == moji_wellness::BreathPhase::Hold) {
            orb_sz = 126;
        } else if (s.phase == moji_wellness::BreathPhase::Exhale) {
            orb_sz = 126 - (70 * prog) / 1000;
        } else {
            orb_sz = 56;
        }

        const lv_color_t accent = lv_color_hex(s.accent_hex);
        lv_obj_set_style_arc_color(breath_arc_, accent, LV_PART_INDICATOR);
        lv_arc_set_value(breath_arc_, prog);
        lv_obj_set_size(breath_circle_, orb_sz, orb_sz);
        lv_obj_align(breath_circle_, LV_ALIGN_CENTER, is_landscape_ ? -62 : 0, 0);
        lv_obj_set_style_border_color(breath_circle_, accent, 0);

        const int rem_s = std::max(1, (s.phase_duration_ms - s.phase_elapsed_ms + 999) / 1000);
        char buf[64];
        std::snprintf(buf, sizeof(buf), "%ds", rem_s);
        lv_label_set_text(breath_sec_label_, buf);
        lv_label_set_text(breath_phase_label_, s.phase_label);

        std::snprintf(buf, sizeof(buf), "Chu kỳ %d/%d · %s",
                      s.cycle_index, s.cycles_total, s.ratio_text.c_str());
        lv_label_set_text(breath_cycle_label_, buf);

        if (is_landscape_) {
            char hint_buf[112];
            std::snprintf(hint_buf, sizeof(hint_buf), "%s\n%s (%s)",
                          s.phase_hint, s.mode_label, s.ratio_text.c_str());
            lv_label_set_text(breath_hint_label_, hint_buf);
            lv_label_set_text(breath_stop_label_, "Nhấn BOOT để dừng");
        } else {
            lv_label_set_text(breath_hint_label_, s.phase_hint);
            char stop_buf[48];
            std::snprintf(stop_buf, sizeof(stop_buf), "%s · BOOT: Dừng", s.mode_label);
            lv_label_set_text(breath_stop_label_, stop_buf);
        }

        lv_obj_clear_flag(breath_overlay_, LV_OBJ_FLAG_HIDDEN);
        lv_obj_move_foreground(breath_overlay_);
        if (low_battery_popup_ != nullptr) {
            lv_obj_move_foreground(low_battery_popup_);
        }
    }

    void UpdatePomodoroOverlayUi() {
        if (pomodoro_overlay_ == nullptr) return;
        const auto s = moji_pomodoro::PomodoroManager::GetInstance().GetSnapshot();
        const bool breathing = moji_wellness::WellnessManager::GetInstance()
                                   .GetBreathingSnapshot().active;
        const auto device_state = Application::GetInstance().GetDeviceState();
        const bool voice_interaction_active =
            device_state == kDeviceStateListening ||
            device_state == kDeviceStateSpeaking ||
            device_state == kDeviceStateUpgrading;
        if (s.state == moji_pomodoro::State::Idle || !dashboard_enabled_ ||
            chat_has_content_ || breathing || voice_interaction_active) {
            if (!lv_obj_has_flag(pomodoro_overlay_, LV_OBJ_FLAG_HIDDEN)) {
                lv_obj_add_flag(pomodoro_overlay_, LV_OBJ_FLAG_HIDDEN);
            }
            return;
        }

        uint32_t accent_hex = 0x3B82F6;
        if (s.phase == moji_pomodoro::Phase::ShortBreak) accent_hex = 0x10B981;
        if (s.phase == moji_pomodoro::Phase::LongBreak) accent_hex = 0xF59E0B;
        if (s.state == moji_pomodoro::State::Paused) accent_hex = 0x94A3B8;
        if (s.state == moji_pomodoro::State::AwaitingTransition) accent_hex = 0xFBBF24;

        const int elapsed = std::clamp(s.duration_seconds - s.remaining_seconds,
                                       0, std::max(1, s.duration_seconds));
        const int progress = (elapsed * 1000) / std::max(1, s.duration_seconds);
        lv_obj_set_style_arc_color(pomodoro_arc_, lv_color_hex(accent_hex), LV_PART_INDICATOR);
        lv_arc_set_value(pomodoro_arc_, progress);

        char buf[112];
        lv_label_set_text(pomodoro_phase_label_,
                          s.state == moji_pomodoro::State::AwaitingTransition
                              ? "HOÀN THÀNH PHIÊN"
                              : (s.state == moji_pomodoro::State::Paused
                                     ? "TẠM DỪNG"
                                     : moji_pomodoro::PomodoroManager::PhaseNameVi(s.phase)));
        std::snprintf(buf, sizeof(buf), "%02d:%02d",
                      s.remaining_seconds / 60, s.remaining_seconds % 60);
        lv_label_set_text(pomodoro_time_label_, buf);
        lv_obj_set_style_text_color(pomodoro_time_label_, lv_color_hex(0xFFFFFF), 0);

        const int session_number = std::min(
            s.completed_in_cycle +
                ((s.phase == moji_pomodoro::Phase::Focus &&
                  s.state != moji_pomodoro::State::AwaitingTransition) ? 1 : 0),
            s.sessions_per_cycle);
        if (s.phase == moji_pomodoro::Phase::LongBreak) {
            std::snprintf(buf, sizeof(buf), "Đã hoàn thành %d/%d phiên · Tổng %d",
                          s.completed_in_cycle, s.sessions_per_cycle, s.completed_total);
        } else {
            std::snprintf(buf, sizeof(buf), "Phiên %d/%d · Tổng %d",
                          session_number, s.sessions_per_cycle, s.completed_total);
        }
        if (!s.task.empty()) {
            const size_t used = std::strlen(buf);
            std::snprintf(buf + used, sizeof(buf) - used, "\n%.42s", s.task.c_str());
        }
        lv_label_set_text(pomodoro_meta_label_, buf);

        const char* hint = "Tập trung · Pause/Resume qua MCP";
        if (s.state == moji_pomodoro::State::Paused) {
            hint = "Tạm dừng · MCP: resume để tiếp tục";
        } else if (s.state == moji_pomodoro::State::AwaitingTransition) {
            if (s.next_phase == moji_pomodoro::Phase::ShortBreak) {
                hint = "BOOT: Bắt đầu nghỉ 5 phút";
            } else if (s.next_phase == moji_pomodoro::Phase::LongBreak) {
                hint = "BOOT: Bắt đầu nghỉ dài 15 phút";
            } else {
                hint = "BOOT: Bắt đầu phiên tập trung tiếp theo";
            }
        } else if (s.phase == moji_pomodoro::Phase::ShortBreak ||
                   s.phase == moji_pomodoro::Phase::LongBreak) {
            hint = "Gợi ý: Breathing Coach · không tự chạy";
        }
        lv_label_set_text(pomodoro_hint_label_, hint);

        lv_obj_clear_flag(pomodoro_overlay_, LV_OBJ_FLAG_HIDDEN);
        const auto alert = moji_wellness::WellnessManager::GetInstance().GetActiveAlert();
        if (!alert.active) {
            lv_obj_move_foreground(pomodoro_overlay_);
        }
        if (low_battery_popup_ != nullptr) {
            lv_obj_move_foreground(low_battery_popup_);
        }
    }

    void UpdateWellnessChipUi() {
        if (wellness_chip_pill_ == nullptr) return;
        char buf[32];
        const bool show = dashboard_enabled_ &&
                          dashboard_page_ != DashboardPage::Assistant &&
                          !chat_has_content_ &&
                          moji_wellness::WellnessManager::GetInstance().FormatBreakChip(buf, sizeof(buf)) &&
                          std::strncmp(buf, "Hoãn", 4) == 0;
        if (!show) {
            lv_obj_add_flag(wellness_chip_pill_, LV_OBJ_FLAG_HIDDEN);
            return;
        }
        lv_label_set_text(wellness_chip_label_, buf);
        lv_obj_clear_flag(wellness_chip_pill_, LV_OBJ_FLAG_HIDDEN);
    }

    void EnqueueWellnessAudio(std::string_view chime, std::string_view voice,
                              uint32_t dedupe_key = 0) {
        if (chime.empty() && voice.empty()) return;
        std::lock_guard<std::mutex> lock(pending_wellness_audio_mutex_);
        if (dedupe_key != 0) {
            for (const auto& item : pending_wellness_audio_) {
                if (item.dedupe_key == dedupe_key) return;
            }
        }
        PendingWellnessAudio item;
        item.chime = chime;
        item.voice = voice;
        item.dedupe_key = dedupe_key;
        pending_wellness_audio_.push_back(item);
    }

    static std::string_view WellnessChimeForAlert(moji_wellness::AlertKind kind) {
        switch (kind) {
            case moji_wellness::AlertKind::Break:
                return Lang::Sounds::OGG_MOJI_WELLNESS_BREAK;
            case moji_wellness::AlertKind::Water:
                return Lang::Sounds::OGG_MOJI_WELLNESS_WATER;
            case moji_wellness::AlertKind::Move:
                return Lang::Sounds::OGG_MOJI_WELLNESS_MOVE;
            case moji_wellness::AlertKind::Eyes:
                return Lang::Sounds::OGG_MOJI_WELLNESS_EYES;
            case moji_wellness::AlertKind::Breathing:
                return Lang::Sounds::OGG_MOJI_WELLNESS_BREATHING;
            case moji_wellness::AlertKind::Focus:
                return Lang::Sounds::OGG_MOJI_WELLNESS_FOCUS;
            case moji_wellness::AlertKind::Custom:
                return Lang::Sounds::OGG_MOJI_WELLNESS_FOCUS;
            default:
                return {};
        }
    }

    void EnqueueWellnessAlertAudio() {
        const auto alert = moji_wellness::WellnessManager::GetInstance().GetActiveAlert();
        if (!alert.active) return;
        const uint32_t kind = static_cast<uint32_t>(alert.kind) + 1u;
        const uint32_t key = (kind << 24) |
                             (static_cast<uint32_t>(alert.source_id) & 0x00FFFFFFu);
        EnqueueWellnessAudio(WellnessChimeForAlert(alert.kind),
                             moji_voice_assets::ForAlert(alert.kind), key);
    }

    void EnqueueWellnessPomodoroAudio() {
        EnqueueWellnessAudio(Lang::Sounds::OGG_MOJI_WELLNESS_POMODORO,
                             moji_voice_assets::ForPomodoro(), 0xA0000001u);
    }

    void TriggerWellnessSound(const std::string_view& sound) {
        // Breathing phase ticks are transient cues, not reminders. Skip them while
        // a conversation/media session is active so stale cues cannot build a backlog.
        if (sound.empty()) return;
        auto& app = Application::GetInstance();
        const auto state = app.GetDeviceState();
        if (state == kDeviceStateSpeaking || state == kDeviceStateListening ||
            state == kDeviceStateUpgrading ||
            moji_media::MojiMediaPlayer::GetInstance().IsPlaying()) {
            return;
        }
        const auto address = reinterpret_cast<uintptr_t>(sound.data());
        const uint32_t key = 0xE0000000u | (static_cast<uint32_t>(address) & 0x0FFFFFFFu);
        EnqueueWellnessAudio(sound, {}, key);
    }

    void ProcessWellnessAudioQueue() {
        auto& app = Application::GetInstance();
        const auto state = app.GetDeviceState();
        if (state == kDeviceStateSpeaking || state == kDeviceStateListening ||
            state == kDeviceStateUpgrading ||
            moji_media::MojiMediaPlayer::GetInstance().IsPlaying()) {
            return;
        }
        if (!app.GetAudioService().IsPlaybackIdle()) return;

        using Stage = PendingWellnessAudio::Stage;
        std::string_view sound;
        Stage starting_stage = Stage::ChimeStarting;
        {
            std::lock_guard<std::mutex> lock(pending_wellness_audio_mutex_);
            if (pending_wellness_audio_.empty()) return;
            auto& item = pending_wellness_audio_.front();

            if (item.stage == Stage::ChimePlaying) {
                if (item.voice.empty()) {
                    pending_wellness_audio_.pop_front();
                    return;
                }
                item.stage = Stage::VoiceReady;
            } else if (item.stage == Stage::VoicePlaying) {
                pending_wellness_audio_.pop_front();
                return;
            }

            if (item.stage == Stage::ChimeReady) {
                sound = item.chime;
                item.stage = Stage::ChimeStarting;
                starting_stage = Stage::ChimeStarting;
            } else if (item.stage == Stage::VoiceReady) {
                sound = item.voice;
                item.stage = Stage::VoiceStarting;
                starting_stage = Stage::VoiceStarting;
            } else {
                return;
            }
        }
        if (sound.empty()) return;

        app.Schedule([this, sound, starting_stage]() {
            auto& scheduled_app = Application::GetInstance();
            const auto scheduled_state = scheduled_app.GetDeviceState();
            if (scheduled_state == kDeviceStateSpeaking ||
                scheduled_state == kDeviceStateListening ||
                scheduled_state == kDeviceStateUpgrading ||
                moji_media::MojiMediaPlayer::GetInstance().IsPlaying() ||
                !scheduled_app.GetAudioService().IsPlaybackIdle()) {
                std::lock_guard<std::mutex> lock(pending_wellness_audio_mutex_);
                if (!pending_wellness_audio_.empty() &&
                    pending_wellness_audio_.front().stage == starting_stage) {
                    pending_wellness_audio_.front().stage =
                        (starting_stage == Stage::ChimeStarting)
                            ? Stage::ChimeReady : Stage::VoiceReady;
                }
                return;
            }

            // AudioService::PlaySound enables the codec output itself when needed.
            scheduled_app.PlaySound(sound);
            std::lock_guard<std::mutex> lock(pending_wellness_audio_mutex_);
            if (!pending_wellness_audio_.empty() &&
                pending_wellness_audio_.front().stage == starting_stage) {
                pending_wellness_audio_.front().stage =
                    (starting_stage == Stage::ChimeStarting)
                        ? Stage::ChimePlaying : Stage::VoicePlaying;
            }
        });
    }

    void CreateDashboard() {
        auto screen = lv_screen_active();
        dashboard_root_ = lv_obj_create(screen);
        lv_obj_set_size(dashboard_root_, screen_w_, screen_h_);
        lv_obj_center(dashboard_root_);
        lv_obj_set_style_radius(dashboard_root_, is_landscape_ ? 0 : 120, 0);
        lv_obj_set_style_bg_color(dashboard_root_, lv_color_hex(0x0A1525), 0);
        lv_obj_set_style_bg_grad_color(dashboard_root_, lv_color_hex(0x060B14), 0);
        lv_obj_set_style_bg_grad_dir(dashboard_root_, LV_GRAD_DIR_VER, 0);
        lv_obj_set_style_bg_opa(dashboard_root_, LV_OPA_COVER, 0);
        lv_obj_set_style_border_width(dashboard_root_, 0, 0);
        lv_obj_set_style_pad_all(dashboard_root_, 0, 0);
        lv_obj_clear_flag(dashboard_root_, LV_OBJ_FLAG_SCROLLABLE);

        BuildAnalogPage();
        BuildDigitalPage();
        BuildLunarPage();
        BuildWeatherPage();
        BuildEmotionPage();
        BuildWellnessWidgets();

        // CreateDashboard: watch face is always rendered as the background layer
        UpdateClockAndLunar(true);
        UpdateWeatherLabels();
        UpdateEmotionVisuals();
        ApplyDashboardOverlayStyle();
        ShowDashboardPage();

        clock_timer_ = lv_timer_create(
            [](lv_timer_t* timer) {
                auto* self = static_cast<CustomLcdDisplay*>(lv_timer_get_user_data(timer));
                if (self == nullptr) return;
                ++self->anim_tick_;
                const std::time_t now = std::time(nullptr);
                if (now != self->last_rendered_sec_) {
                    self->UpdateClockAndLunar(false);
                }
                if ((self->anim_tick_ % 2u == 0u) &&
                    (self->emotion_override_active_ ||
                     (self->dashboard_enabled_ && self->dashboard_page_ == DashboardPage::Emotion))) {
                    self->UpdateEmotionVisuals();
                }
                if (self->anim_tick_ % 25u == 5u &&
                    moji_weather::WeatherService::GetInstance().NeedsUpdate()) {
                    self->StartWeatherFetchTask();
                }
                // The queue is pumped again after this tick's reminder events are added.
                // No request is dropped just because a conversation/media session is active.
                // Keep deadline detection responsive, but avoid redrawing the full-screen
                // Pomodoro overlay five times per second. The visible timer has 1s precision.
                const auto ptick = moji_pomodoro::PomodoroManager::GetInstance().Tick();
                if (ptick.state_changed || (self->anim_tick_ % 5u == 0u)) {
                    self->UpdatePomodoroOverlayUi();
                }
                if (ptick.transition_due) {
                    // If the user is running Breathing Coach, let that audio/UI
                    // finish first. The Pomodoro phase remains pending for BOOT/MCP.
                    const bool breathing_active =
                        moji_wellness::WellnessManager::GetInstance()
                            .GetBreathingSnapshot().active;
                    if (!breathing_active) {
                        self->EnqueueWellnessPomodoroAudio();
                        const std::string toast = ptick.message;
                        Application::GetInstance().Schedule([self, toast]() {
                            if (self != nullptr) {
                                self->ShowNotification(toast.c_str(), 5000);
                            }
                        });
                    }
                }
                const auto wtick = moji_wellness::WellnessManager::GetInstance().Tick();
                if (wtick.alert_changed) {
                    self->UpdateAlertOverlayUi();
                }
                if (wtick.breathing_changed || wtick.breathing_just_finished) {
                    self->UpdateBreathingOverlayUi();
                }
                if (self->anim_tick_ % 5u == 0u || wtick.alert_changed || wtick.breathing_just_finished) {
                    self->UpdateWellnessChipUi();
                }
                if (wtick.play_complete_sound) {
                    self->EnqueueWellnessAudio(Lang::Sounds::OGG_SUCCESS, {}, 0xD0000002u);
                } else if (wtick.play_alert_sound) {
                    self->EnqueueWellnessAlertAudio();
                } else if (wtick.play_phase_sound) {
                    self->TriggerWellnessSound(Lang::Sounds::OGG_POPUP);
                }
                if (!wtick.alert_toast.empty()) {
                    const std::string toast = wtick.alert_toast;
                    Application::GetInstance().Schedule([self, toast]() {
                        if (self != nullptr) {
                            self->ShowNotification(toast.c_str(), 5000);
                        }
                    });
                }
                if (!wtick.completion_toast.empty()) {
                    const std::string toast = wtick.completion_toast;
                    Application::GetInstance().Schedule([self, toast]() {
                        if (self != nullptr) {
                            self->ShowNotification(toast.c_str(), 4000);
                        }
                    });
                }
                self->ProcessWellnessAudioQueue();

                if (self->auto_rotate_enabled_ && self->idle_status_ &&
                    self->dashboard_enabled_ && !self->emotion_override_active_ &&
                    self->dashboard_page_ != DashboardPage::Assistant) {
                    self->auto_rotate_elapsed_ms_ += 200;
                    if (self->auto_rotate_elapsed_ms_ >= self->auto_rotate_interval_seconds_ * 1000u) {
                        self->auto_rotate_elapsed_ms_ = 0;
                        self->CyclePageLocked(true);
                    }
                }
            }, 200, this);
    }

    void CyclePageLocked(bool skip_unavailable_weather) {
        switch (dashboard_page_) {
            case DashboardPage::Analog:
                dashboard_page_ = DashboardPage::Digital;
                break;
            case DashboardPage::Digital:
                dashboard_page_ = DashboardPage::Lunar;
                break;
            case DashboardPage::Lunar:
                dashboard_page_ = (skip_unavailable_weather && !weather_available_)
                                      ? DashboardPage::Emotion
                                      : DashboardPage::Weather;
                break;
            case DashboardPage::Weather:
                dashboard_page_ = DashboardPage::Emotion;
                break;
            case DashboardPage::Emotion:
            case DashboardPage::Assistant:
                dashboard_page_ = DashboardPage::Analog;
                break;
        }
        dashboard_enabled_ = true;
        emotion_override_active_ = false;
        SavePreferredPage(dashboard_page_);
        ShowDashboardPage();
    }

    void UpdateHoangDaoSummaryLabels() {
        // Deliberately no text verdicts: day type is shown by the background,
        // and current-hour quality is shown by the analog hand colors.
    }

    void UpdateClockAndLunar(bool force) {
        if (digital_time_label_ == nullptr) return;
        const std::time_t now = std::time(nullptr);
        if (!force && now == last_rendered_sec_) return;
        last_rendered_sec_ = now;

        if (now < 1700000000) {
            time_synced_ = false;
            ApplyHoangDaoTheme(false, false, false);
            lv_label_set_text(analog_date_label_, "Chờ đồng bộ giờ\nÂL --/--");
            lv_label_set_text(digital_date_label_, "Đang đồng bộ giờ...");
            lv_label_set_text(digital_lunar_label_, "ÂL --/--");
            lv_label_set_text(digital_time_label_, "--:--");
            lv_label_set_text(digital_sec_label_, "--");
            lv_label_set_text(lunar_solar_label_, "--:-- · Chờ NTP");
            lv_label_set_text(lunar_date_label_, "ÂL --/--");
            lv_label_set_text(lunar_canchi_label_, "Ngày -- · Năm --");
            lv_label_set_text(lunar_good_hours_label_, "--");
            lv_label_set_text(weather_time_label_, "--:--");
            lv_label_set_text(weather_date_label_, "Chờ đồng bộ giờ\nÂL --/--");
            lv_label_set_text(emotion_time_label_, "--:--");
            lv_label_set_text(emotion_date_label_, "Chờ đồng bộ giờ\nÂL --/--");
            UpdateHoangDaoSummaryLabels();
            return;
        }

        std::tm local{};
        localtime_r(&now, &local);
        const auto lunar = moji_lunar::ComputeLunarInfo(local);

        const int prev_theme = last_theme_key_;
        time_synced_ = true;
        current_good_day_ = lunar.is_good_day;
        current_good_hour_ = lunar.is_good_hour;
        ApplyHoangDaoTheme(lunar.is_good_day, lunar.is_good_hour, true);

        char buf[160];

        std::snprintf(buf, sizeof(buf), "%02d:%02d", local.tm_hour, local.tm_min);
        lv_label_set_text(digital_time_label_, buf);
        lv_label_set_text(weather_time_label_, buf);
        lv_label_set_text(emotion_time_label_, buf);

        std::snprintf(buf, sizeof(buf), "%02d", local.tm_sec);
        lv_label_set_text(digital_sec_label_, buf);
        if (digital_sec_arc_ != nullptr) {
            lv_arc_set_value(digital_sec_arc_, local.tm_sec);
        }
        if (digital_sec_bar_ != nullptr) {
            lv_bar_set_value(digital_sec_bar_, local.tm_sec, LV_ANIM_OFF);
        }

        std::snprintf(buf, sizeof(buf), "%s · %02d/%02d/%04d\nÂL %02d/%02d%s",
                      moji_lunar::kWeekdaysShort[lunar.solar_wday],
                      lunar.solar_day, lunar.solar_month, lunar.solar_year,
                      lunar.day, lunar.month, lunar.leap ? "+" : "");
        lv_label_set_text(weather_date_label_, buf);
        lv_label_set_text(emotion_date_label_, buf);
        if (is_landscape_) {
            std::snprintf(buf, sizeof(buf), "%s %02d/%02d/%04d\nÂL %02d/%02d%s",
                          moji_lunar::kWeekdaysShort[lunar.solar_wday],
                          lunar.solar_day, lunar.solar_month, lunar.solar_year,
                          lunar.day, lunar.month, lunar.leap ? "+" : "");
        } else {
            std::snprintf(buf, sizeof(buf), "%s · %02d/%02d/%04d\nÂL %02d/%02d%s",
                          moji_lunar::kWeekdaysShort[lunar.solar_wday],
                          lunar.solar_day, lunar.solar_month, lunar.solar_year,
                          lunar.day, lunar.month, lunar.leap ? "+" : "");
        }
        lv_label_set_text(analog_date_label_, buf);

        std::snprintf(buf, sizeof(buf), "%s · %02d/%02d/%04d",
                      moji_lunar::kWeekdaysFull[lunar.solar_wday],
                      lunar.solar_day, lunar.solar_month, lunar.solar_year);
        lv_label_set_text(digital_date_label_, buf);

        std::snprintf(buf, sizeof(buf), "ÂL %02d/%02d%s · %s %s",
                      lunar.day, lunar.month, lunar.leap ? "+" : "",
                      moji_lunar::kCanNames[lunar.day_can], moji_lunar::kChiNames[lunar.day_chi]);
        lv_label_set_text(digital_lunar_label_, buf);

        // Analog clock hands with balanced tail
        const double hour_angle = ((local.tm_hour % 12) + local.tm_min / 60.0) * 30.0 - 90.0;
        const double minute_angle = (local.tm_min + local.tm_sec / 60.0) * 6.0 - 90.0;
        const double second_angle = local.tm_sec * 6.0 - 90.0;
        const int dial_cx = is_landscape_ ? 92 : 120;
        const int dial_cy = 120;
        auto set_hand = [dial_cx, dial_cy](lv_point_precise_t (&pts)[2], double deg, double len, double tail) {
            const double rad = deg * 0.017453292519943295;
            pts[0].x = dial_cx - static_cast<int>(std::lround(std::cos(rad) * tail));
            pts[0].y = dial_cy - static_cast<int>(std::lround(std::sin(rad) * tail));
            pts[1].x = dial_cx + static_cast<int>(std::lround(std::cos(rad) * len));
            pts[1].y = dial_cy + static_cast<int>(std::lround(std::sin(rad) * len));
        };
        // Shorter portrait hands leave the lower date complication legible.
        set_hand(hour_points_, hour_angle, is_landscape_ ? 44.0 : 42.0, 9.0);
        set_hand(minute_points_, minute_angle, is_landscape_ ? 66.0 : 48.0, 11.0);
        set_hand(second_points_, second_angle, is_landscape_ ? 76.0 : 50.0, 14.0);
        lv_line_set_points(hour_hand_, hour_points_, 2);
        lv_line_set_points(minute_hand_, minute_points_, 2);
        lv_line_set_points(second_hand_, second_points_, 2);

        // Lunar + Hoang Dao page
        std::snprintf(buf, sizeof(buf), "%02d:%02d · %s %02d/%02d/%04d",
                      local.tm_hour, local.tm_min,
                      moji_lunar::kWeekdaysShort[lunar.solar_wday],
                      lunar.solar_day, lunar.solar_month, lunar.solar_year);
        lv_label_set_text(lunar_solar_label_, buf);

        std::snprintf(buf, sizeof(buf), "ÂL %02d/%02d%s",
                      lunar.day, lunar.month, lunar.leap ? "+" : "");
        lv_label_set_text(lunar_date_label_, buf);

        std::snprintf(buf, sizeof(buf), "Ngày %s %s · %s %s%s",
                      moji_lunar::kCanNames[lunar.day_can], moji_lunar::kChiNames[lunar.day_chi],
                      moji_lunar::kCanNames[lunar.year_can], moji_lunar::kChiNames[lunar.year_chi],
                      lunar.leap ? " (Nhuận)" : "");
        lv_label_set_text(lunar_canchi_label_, buf);

        moji_lunar::FormatGoodHoursTwoLines(lunar.auspicious_hours_mask, buf, sizeof(buf));
        lv_label_set_text(lunar_good_hours_label_, buf);

        UpdateHoangDaoSummaryLabels();
        if (prev_theme != last_theme_key_) {
            UpdateEmotionVisuals();
        }
    }

    void UpdateWeatherLabels() {
        if (weather_temp_label_ == nullptr) return;
        UpdateWeatherIconStyle(weather_hero_icon_);
        UpdateWeatherIconStyle(digital_weather_icon_);

        if (!weather_available_) {
            lv_label_set_text(weather_temp_label_, "--°C");
            std::string fallback = weather_city_ + " · Chưa có dữ liệu";
            lv_label_set_text(weather_detail_label_, fallback.c_str());
            const char* dig_fallback = "--°C";
            lv_label_set_text(digital_weather_label_, dig_fallback);
            lv_label_set_text(digital_weather_stats_label_, "Ẩm --% · Gió -- km/h");
            lv_label_set_text(weather_humidity_label_, "Ẩm --%");
            lv_label_set_text(weather_wind_label_, "Gió --");
            UpdateHoangDaoSummaryLabels();
            return;
        }

        char buf[128];
        std::snprintf(buf, sizeof(buf), "%d°C", weather_temperature_c_);
        lv_label_set_text(weather_temp_label_, buf);

        std::snprintf(buf, sizeof(buf), "%s · %s",
                      weather_city_.c_str(), weather_condition_.c_str());
        lv_label_set_text(weather_detail_label_, buf);

        std::snprintf(buf, sizeof(buf), "%d°C", weather_temperature_c_);
        lv_label_set_text(digital_weather_label_, buf);

        std::snprintf(buf, sizeof(buf), "Ẩm %d%% · Gió %d km/h",
                      weather_humidity_, weather_wind_kmh_);
        lv_label_set_text(digital_weather_stats_label_, buf);

        std::snprintf(buf, sizeof(buf), "Ẩm %d%%", weather_humidity_);
        lv_label_set_text(weather_humidity_label_, buf);
        std::snprintf(buf, sizeof(buf), "Gió %d km/h", weather_wind_kmh_);
        lv_label_set_text(weather_wind_label_, buf);
        UpdateHoangDaoSummaryLabels();
    }

    static void StyleEye(lv_obj_t* eye, int x, int y, int w, int h, int r,
                         int rot_tenths, lv_color_t color) {
        lv_obj_set_size(eye, w, h);
        lv_obj_set_style_radius(eye, r, 0);
        lv_obj_set_style_bg_color(eye, color, 0);
        lv_obj_set_style_transform_pivot_x(eye, w / 2, 0);
        lv_obj_set_style_transform_pivot_y(eye, h / 2, 0);
        lv_obj_set_style_transform_rotation(eye, rot_tenths, 0);
        lv_obj_align(eye, LV_ALIGN_CENTER, x, y);
    }

    void UpdateEmotionVisuals() {
        if (eye_left_ == nullptr) return;
        std::string e = current_emotion_;
        if (e == "neutral" && time_synced_) {
            if (current_good_hour_) {
                e = "happy";
            } else if (!current_good_day_) {
                e = "sleepy";
            }
        }
        const unsigned phase_tick = anim_tick_ / 2u;
        const int bob = (phase_tick % 4 == 1 || phase_tick % 4 == 2) ? -2 : 0;
        const bool blink = (phase_tick % 8 == 7) && e != "sleepy" && e != "winking" && e != "cool";

        lv_color_t eye_color = lv_color_hex(
            time_synced_ ? (current_good_day_ ? 0xFBBF24 : 0x94A3B8) : 0x38BDF8);
        lv_color_t glow_color = lv_color_hex(
            time_synced_ ? (current_good_day_ ? 0x0C2E3A : 0x1E232C) : 0x0B192E);
        bool show_pupils = true;
        bool show_blush = false;
        bool show_shades = false;
        const char* acc = "";
        int mouth_w = 24, mouth_h = 6, mouth_y = 34 + bob, mouth_r = 3;

        if (e == "happy" || e == "laughing" || e == "funny") {
            eye_color = lv_color_hex(0x34D399);
            glow_color = lv_color_hex(current_good_day_ ? 0x0A302B : 0x1A2524);
            show_blush = true;
            show_pupils = false;
            mouth_w = (e == "laughing") ? 38 : 30;
            mouth_h = (e == "laughing") ? 18 : 12;
            mouth_r = 9;
        } else if (e == "loving" || e == "kissy") {
            eye_color = lv_color_hex(0xF472B6);
            glow_color = lv_color_hex(0x281022);
            show_blush = true;
            acc = "<3";
            mouth_w = (e == "kissy") ? 14 : 26;
            mouth_h = (e == "kissy") ? 14 : 10;
            mouth_r = 7;
        } else if (e == "cool" || e == "confident") {
            eye_color = lv_color_hex(0xA78BFA);
            glow_color = lv_color_hex(0x1B1330);
            show_shades = (e == "cool");
            show_pupils = !show_shades;
            mouth_w = 28;
            mouth_h = 5;
        } else if (e == "angry") {
            eye_color = lv_color_hex(0xF87171);
            glow_color = lv_color_hex(0x2B1114);
            show_pupils = false;
            mouth_w = 26;
            mouth_h = 6;
            acc = "!";
        } else if (e == "sad" || e == "crying") {
            eye_color = lv_color_hex(0x60A5FA);
            glow_color = lv_color_hex(0x0D1A30);
            show_pupils = false;
            mouth_w = 22;
            mouth_h = 6;
            mouth_y = 38 + bob;
            if (e == "crying") acc = "T_T";
        } else if (e == "sleepy" || e == "relaxed") {
            eye_color = lv_color_hex(0x94A3B8);
            glow_color = lv_color_hex(0x1B2028);
            show_pupils = false;
            acc = (e == "sleepy" && current_emotion_ == "sleepy") ? "zZ" : "";
            mouth_w = 18;
            mouth_h = 6;
        } else if (e == "surprised" || e == "shocked") {
            eye_color = lv_color_hex(0xFACC15);
            glow_color = lv_color_hex(0x27210B);
            mouth_w = 18;
            mouth_h = 18;
            mouth_r = 9;
            acc = (e == "shocked") ? "!!" : "!";
        } else if (e == "thinking" || e == "confused") {
            eye_color = lv_color_hex(0x38BDF8);
            glow_color = lv_color_hex(0x0B192E);
            acc = "?";
            mouth_w = 18;
            mouth_h = 5;
        } else if (e == "embarrassed" || e == "delicious" || e == "silly") {
            eye_color = lv_color_hex(0xFB923C);
            glow_color = lv_color_hex(0x29180B);
            show_blush = true;
            mouth_w = 24;
            mouth_h = 10;
            mouth_r = 5;
        }

        lv_obj_set_style_bg_color(emotion_glow_, glow_color, 0);

        const int eye_dx = is_landscape_ ? 56 : 44;
        if (blink) {
            StyleEye(eye_left_, -eye_dx, -4 + bob, 48, 8, 4, 0, eye_color);
            StyleEye(eye_right_, eye_dx, -4 + bob, 48, 8, 4, 0, eye_color);
            show_pupils = false;
        } else if (e == "happy" || e == "laughing" || e == "funny") {
            StyleEye(eye_left_, -eye_dx, -8 + bob, 48, 22, 11, 0, eye_color);
            StyleEye(eye_right_, eye_dx, -8 + bob, 48, 22, 11, 0, eye_color);
        } else if (e == "winking") {
            StyleEye(eye_left_, -eye_dx, -4 + bob, 44, 54, 20, 0, eye_color);
            StyleEye(eye_right_, eye_dx, -2 + bob, 48, 10, 5, -60, eye_color);
        } else if (e == "cool") {
            StyleEye(eye_left_, -(eye_dx + 2), -8 + bob, 56, 30, 8, 0, eye_color);
            StyleEye(eye_right_, eye_dx + 2, -8 + bob, 56, 30, 8, 0, eye_color);
        } else if (e == "angry") {
            StyleEye(eye_left_, -eye_dx, -4 + bob, 48, 38, 12, 180, eye_color);
            StyleEye(eye_right_, eye_dx, -4 + bob, 48, 38, 12, -180, eye_color);
        } else if (e == "sad" || e == "crying") {
            StyleEye(eye_left_, -eye_dx, -2 + bob, 46, 36, 16, -140, eye_color);
            StyleEye(eye_right_, eye_dx, -2 + bob, 46, 36, 16, 140, eye_color);
        } else if (e == "sleepy" || e == "relaxed") {
            StyleEye(eye_left_, -eye_dx, 0 + bob, 46, 11, 5, 0, eye_color);
            StyleEye(eye_right_, eye_dx, 0 + bob, 46, 11, 5, 0, eye_color);
        } else if (e == "surprised" || e == "shocked") {
            StyleEye(eye_left_, -eye_dx, -8 + bob, 48, 60, 24, 0, eye_color);
            StyleEye(eye_right_, eye_dx, -8 + bob, 48, 60, 24, 0, eye_color);
        } else if (e == "thinking" || e == "confused") {
            StyleEye(eye_left_, -eye_dx, -8 + bob, 44, 50, 18, 0, eye_color);
            StyleEye(eye_right_, eye_dx, -2 + bob, 44, 28, 14, 0, eye_color);
        } else {
            StyleEye(eye_left_, -eye_dx, -4 + bob, 46, 52, 20, 0, eye_color);
            StyleEye(eye_right_, eye_dx, -4 + bob, 46, 52, 20, 0, eye_color);
        }

        if (show_pupils) {
            lv_obj_clear_flag(pupil_left_, LV_OBJ_FLAG_HIDDEN);
            if (e == "winking") {
                lv_obj_add_flag(pupil_right_, LV_OBJ_FLAG_HIDDEN);
            } else {
                lv_obj_clear_flag(pupil_right_, LV_OBJ_FLAG_HIDDEN);
            }
        } else {
            lv_obj_add_flag(pupil_left_, LV_OBJ_FLAG_HIDDEN);
            lv_obj_add_flag(pupil_right_, LV_OBJ_FLAG_HIDDEN);
        }

        if (show_blush) {
            lv_obj_clear_flag(blush_left_, LV_OBJ_FLAG_HIDDEN);
            lv_obj_clear_flag(blush_right_, LV_OBJ_FLAG_HIDDEN);
        } else {
            lv_obj_add_flag(blush_left_, LV_OBJ_FLAG_HIDDEN);
            lv_obj_add_flag(blush_right_, LV_OBJ_FLAG_HIDDEN);
        }

        if (show_shades) {
            lv_obj_clear_flag(shades_bridge_, LV_OBJ_FLAG_HIDDEN);
            lv_obj_align(shades_bridge_, LV_ALIGN_CENTER, 0, -14 + bob);
        } else {
            lv_obj_add_flag(shades_bridge_, LV_OBJ_FLAG_HIDDEN);
        }

        lv_obj_set_size(mouth_box_, mouth_w, mouth_h);
        lv_obj_set_style_radius(mouth_box_, mouth_r, 0);
        lv_obj_set_style_bg_color(mouth_box_, eye_color, 0);
        lv_obj_align(mouth_box_, LV_ALIGN_CENTER, 0, mouth_y);

        lv_label_set_text(emotion_acc_label_, acc);
        lv_obj_set_style_text_color(emotion_acc_label_, eye_color, 0);
    }

    void ApplyDashboardOverlayStyle(const char* role = nullptr) {
        if (!dashboard_enabled_ && !emotion_override_active_) {
            if (emoji_box_ != nullptr) {
                lv_obj_clear_flag(emoji_box_, LV_OBJ_FLAG_HIDDEN);
            }
            return;
        }
        if (emoji_box_ != nullptr) {
            lv_obj_add_flag(emoji_box_, LV_OBJ_FLAG_HIDDEN);
        }
        if (top_bar_ != nullptr) {
            lv_obj_set_style_bg_opa(top_bar_, LV_OPA_TRANSP, 0);
            lv_obj_set_style_pad_top(top_bar_, is_landscape_ ? 10 : 8, 0);
            lv_obj_set_style_pad_left(top_bar_, is_landscape_ ? 14 : 46, 0);
            lv_obj_set_style_pad_right(top_bar_, is_landscape_ ? 14 : 46, 0);
        }
        const lv_color_t icon_color = lv_color_hex(0xCBD5E1);
        if (network_label_ != nullptr) lv_obj_set_style_text_color(network_label_, icon_color, 0);
        if (mute_label_ != nullptr) lv_obj_set_style_text_color(mute_label_, icon_color, 0);
        if (battery_label_ != nullptr) lv_obj_set_style_text_color(battery_label_, icon_color, 0);

        if (status_bar_ != nullptr) {
            lv_obj_set_style_bg_opa(status_bar_, LV_OPA_TRANSP, 0);
            lv_obj_set_style_pad_top(status_bar_, is_landscape_ ? 10 : 8, 0);
            lv_obj_set_style_pad_left(status_bar_, is_landscape_ ? 48 : 72, 0);
            lv_obj_set_style_pad_right(status_bar_, is_landscape_ ? 48 : 72, 0);
        }
        if (notification_label_ != nullptr) {
            lv_obj_set_style_text_font(notification_label_, &moji_font_vi_14, 0);
            lv_obj_set_style_text_color(notification_label_, lv_color_hex(0xFDE68A), 0);
        }
        if (status_label_ != nullptr) {
            lv_obj_set_style_text_font(status_label_, &moji_font_vi_14, 0);
            const char* cur_status = lv_label_get_text(status_label_);
            lv_color_t st_color = lv_color_hex(0x94A3B8);
            if (cur_status != nullptr) {
                if (std::strcmp(cur_status, Lang::Strings::LISTENING) == 0) {
                    st_color = lv_color_hex(0x38BDF8);
                } else if (std::strcmp(cur_status, Lang::Strings::SPEAKING) == 0) {
                    st_color = lv_color_hex(0x34D399);
                } else if (std::strcmp(cur_status, Lang::Strings::CONNECTING) == 0) {
                    st_color = lv_color_hex(0xFDE68A);
                }
            }
            lv_obj_set_style_text_color(status_label_, st_color, 0);
        }
        if (bottom_bar_ != nullptr) {
            lv_color_t border_col = lv_color_hex(0x334155);
            if (role != nullptr) {
                if (std::strcmp(role, "user") == 0) {
                    border_col = lv_color_hex(0x38BDF8);
                } else if (std::strcmp(role, "assistant") == 0) {
                    border_col = lv_color_hex(0x34D399);
                }
            }
            lv_obj_set_width(bottom_bar_, is_landscape_ ? 288 : 196);
            lv_obj_set_height(bottom_bar_, LV_SIZE_CONTENT);
            lv_obj_set_style_max_height(bottom_bar_, 86, 0);
            lv_obj_set_style_radius(bottom_bar_, 14, 0);
            lv_obj_set_style_bg_color(bottom_bar_, lv_color_hex(0x091120), 0);
            lv_obj_set_style_bg_opa(bottom_bar_, LV_OPA_80, 0);
            lv_obj_set_style_border_width(bottom_bar_, 1, 0);
            lv_obj_set_style_border_color(bottom_bar_, border_col, 0);
            lv_obj_set_style_pad_all(bottom_bar_, 8, 0);
            lv_obj_align(bottom_bar_, LV_ALIGN_BOTTOM_MID, 0, is_landscape_ ? -10 : -22);
        }
        if (chat_message_label_ != nullptr) {
            lv_obj_set_width(chat_message_label_, is_landscape_ ? 268 : 178);
            lv_label_set_long_mode(chat_message_label_, LV_LABEL_LONG_WRAP);
            lv_obj_set_style_text_font(chat_message_label_, &moji_font_vi_14, 0);
            lv_obj_set_style_text_color(chat_message_label_, lv_color_hex(0xF8FAFC), 0);
            lv_obj_align(chat_message_label_, LV_ALIGN_CENTER, 0, 0);
        }
    }

    void ShowDashboardPage() {
        if (dashboard_root_ == nullptr) return;
        const bool show_emotion_override = emotion_override_active_;
        if ((!dashboard_enabled_ && !show_emotion_override) ||
            (dashboard_page_ == DashboardPage::Assistant && !show_emotion_override)) {
            lv_obj_add_flag(dashboard_root_, LV_OBJ_FLAG_HIDDEN);
            if (emoji_box_ != nullptr) {
                lv_obj_clear_flag(emoji_box_, LV_OBJ_FLAG_HIDDEN);
            }
            if (alert_card_ != nullptr && !lv_obj_has_flag(alert_card_, LV_OBJ_FLAG_HIDDEN)) {
                lv_obj_move_foreground(alert_card_);
            }
            if (breath_overlay_ != nullptr && !lv_obj_has_flag(breath_overlay_, LV_OBJ_FLAG_HIDDEN)) {
                lv_obj_move_foreground(breath_overlay_);
            }
            if (low_battery_popup_ != nullptr) lv_obj_move_foreground(low_battery_popup_);
            return;
        }
        lv_obj_clear_flag(dashboard_root_, LV_OBJ_FLAG_HIDDEN);
        lv_obj_move_foreground(dashboard_root_);
        if (preview_image_ != nullptr) lv_obj_move_foreground(preview_image_);
        if (top_bar_ != nullptr) lv_obj_move_foreground(top_bar_);
        if (status_bar_ != nullptr) lv_obj_move_foreground(status_bar_);
        if (bottom_bar_ != nullptr) lv_obj_move_foreground(bottom_bar_);
        if (alert_card_ != nullptr && !lv_obj_has_flag(alert_card_, LV_OBJ_FLAG_HIDDEN)) {
            lv_obj_move_foreground(alert_card_);
        }
        if (breath_overlay_ != nullptr && !lv_obj_has_flag(breath_overlay_, LV_OBJ_FLAG_HIDDEN)) {
            lv_obj_move_foreground(breath_overlay_);
        }
        if (low_battery_popup_ != nullptr) lv_obj_move_foreground(low_battery_popup_);
        ApplyDashboardOverlayStyle();

        lv_obj_add_flag(analog_page_, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(digital_page_, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(lunar_page_, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(weather_page_, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(emotion_page_, LV_OBJ_FLAG_HIDDEN);

        const DashboardPage effective_page =
            show_emotion_override ? DashboardPage::Emotion : dashboard_page_;
        switch (effective_page) {
            case DashboardPage::Analog:
                lv_obj_clear_flag(analog_page_, LV_OBJ_FLAG_HIDDEN);
                break;
            case DashboardPage::Digital:
                lv_obj_clear_flag(digital_page_, LV_OBJ_FLAG_HIDDEN);
                break;
            case DashboardPage::Lunar:
                lv_obj_clear_flag(lunar_page_, LV_OBJ_FLAG_HIDDEN);
                break;
            case DashboardPage::Weather:
                lv_obj_clear_flag(weather_page_, LV_OBJ_FLAG_HIDDEN);
                break;
            case DashboardPage::Emotion:
                UpdateEmotionVisuals();
                lv_obj_clear_flag(emotion_page_, LV_OBJ_FLAG_HIDDEN);
                break;
            case DashboardPage::Assistant:
                lv_obj_add_flag(dashboard_root_, LV_OBJ_FLAG_HIDDEN);
                break;
        }
    }

public:
    CustomLcdDisplay(esp_lcd_panel_io_handle_t io_handle,
                     esp_lcd_panel_handle_t panel_handle,
                     int width, int height, int offset_x, int offset_y,
                     bool mirror_x, bool mirror_y, bool swap_xy)
        : SpiLcdDisplay(io_handle, panel_handle, width, height, offset_x, offset_y,
                        mirror_x, mirror_y, swap_xy),
          screen_w_(width),
          screen_h_(height),
          is_landscape_(width >= 300 && height <= 260) {}

    ~CustomLcdDisplay() override {
        if (clock_timer_ != nullptr) {
            DisplayLockGuard lock(this);
            lv_timer_delete(clock_timer_);
            clock_timer_ = nullptr;
        }
    }

    void SetupUI() override {
        SpiLcdDisplay::SetupUI();
        if (dashboard_root_ != nullptr) return;
        DisplayLockGuard lock(this);
        AttachVietnameseFallback(current_theme_);
        if (!is_landscape_) {
            // Keep the status text away from the circular panel's clipped edges.
            lv_obj_set_style_pad_left(status_bar_, LV_HOR_RES * 0.33, 0);
            lv_obj_set_style_pad_right(status_bar_, LV_HOR_RES * 0.33, 0);
        }
        Settings settings("moji_ui", false);
        const std::string tz_posix = settings.GetString("tz_posix", "ICT-7");
        setenv("TZ", tz_posix.empty() ? "ICT-7" : tz_posix.c_str(), 1);
        tzset();
        moji_wellness::WellnessManager::GetInstance().Initialize();
        bool ok = false;
        const auto saved = ParsePage(settings.GetString("page", "digital"), &ok);
        dashboard_page_ = (ok && saved != DashboardPage::Assistant) ? saved : DashboardPage::Digital;
        CreateDashboard();
    }

    void SetTheme(Theme* theme) override {
        SpiLcdDisplay::SetTheme(theme);
        DisplayLockGuard lock(this);
        AttachVietnameseFallback(theme);
        ShowDashboardPage();
    }

    bool SetEmotion(const char* emotion) override {
        const bool shown = SpiLcdDisplay::SetEmotion(emotion);
        if (emotion == nullptr) return shown;

        DisplayLockGuard lock(this);
        current_emotion_ = emotion;
        if (std::strcmp(emotion, "neutral") == 0) {
            emotion_override_active_ = false;
        } else if (idle_status_ && dashboard_page_ != DashboardPage::Assistant) {
            emotion_override_active_ = true;
        }
        UpdateEmotionVisuals();
        ShowDashboardPage();
        return true;
    }

    void SetStatus(const char* status) override {
        SpiLcdDisplay::SetStatus(status);
        const bool idle = status != nullptr &&
                          std::strcmp(status, Lang::Strings::STANDBY) == 0;
        if (!idle) {
            moji_media::MojiMediaPlayer::GetInstance().OnDeviceStateChanged(
                Application::GetInstance().GetDeviceState());
        }
        DisplayLockGuard lock(this);
        const bool was_idle = idle_status_;
        idle_status_ = idle;
        if (!idle) {
            emotion_override_active_ = false;
        } else if (!was_idle) {
            emotion_override_active_ = false;
            UpdateClockAndLunar(true);
        }
        ShowDashboardPage();
    }

    void SetChatMessage(const char* role, const char* content) override {
        SpiLcdDisplay::SetChatMessage(role, content);
        DisplayLockGuard lock(this);
        chat_has_content_ = (content != nullptr && content[0] != '\0');
        UpdateWellnessChipUi();
        if (dashboard_enabled_ || emotion_override_active_) {
            ApplyDashboardOverlayStyle(role);
            if (bottom_bar_ != nullptr && chat_has_content_) {
                lv_obj_move_foreground(bottom_bar_);
            }
        }
    }

    void ClearChatMessages() override {
        SpiLcdDisplay::ClearChatMessages();
        DisplayLockGuard lock(this);
        chat_has_content_ = false;
        UpdateWellnessChipUi();
        ShowDashboardPage();
    }

    void RemoveChatMessage(const char* role, const char* content) override {
        SpiLcdDisplay::RemoveChatMessage(role, content);
        DisplayLockGuard lock(this);
        chat_has_content_ = false;
        UpdateWellnessChipUi();
        ShowDashboardPage();
    }

    bool SetDashboardPage(const std::string& page) {
        DisplayLockGuard lock(this);
        bool ok = false;
        const auto parsed = ParsePage(page, &ok);
        if (!ok) return false;
        dashboard_page_ = parsed;
        dashboard_enabled_ = (parsed != DashboardPage::Assistant);
        emotion_override_active_ = false;
        SavePreferredPage(parsed);
        if (!dashboard_enabled_ && current_theme_ != nullptr) {
            SpiLcdDisplay::SetTheme(current_theme_);
        }
        UpdateClockAndLunar(true);
        UpdateWeatherLabels();
        ShowDashboardPage();
        return true;
    }

    void NextDashboardPage() {
        DisplayLockGuard lock(this);
        CyclePageLocked(false);
    }

    void SetAutoRotate(bool enabled, unsigned interval_seconds) {
        DisplayLockGuard lock(this);
        auto_rotate_enabled_ = enabled;
        auto_rotate_interval_seconds_ = std::clamp(interval_seconds, 10u, 120u);
        auto_rotate_elapsed_ms_ = 0;
    }

    bool SetTimezoneOffsetHours(int gmt_hours) {
        const int h = std::clamp(gmt_hours, -12, 14);
        char posix_tz[24];
        if (h == 7) {
            std::snprintf(posix_tz, sizeof(posix_tz), "ICT-7");
        } else if (h == 0) {
            std::snprintf(posix_tz, sizeof(posix_tz), "UTC0");
        } else if (h > 0) {
            std::snprintf(posix_tz, sizeof(posix_tz), "UTC-%d", h);
        } else {
            std::snprintf(posix_tz, sizeof(posix_tz), "UTC+%d", -h);
        }
        {
            Settings settings("moji_ui", true);
            settings.SetString("tz_posix", posix_tz);
        }
        DisplayLockGuard lock(this);
        setenv("TZ", posix_tz, 1);
        tzset();
        UpdateClockAndLunar(true);
        ShowDashboardPage();
        return true;
    }

    void RefreshWellnessUi() {
        DisplayLockGuard lock(this);
        UpdatePomodoroOverlayUi();
        UpdateAlertOverlayUi();
        UpdateBreathingOverlayUi();
        UpdateWellnessChipUi();
    }

    bool HandleWellnessPrimaryClick() {
        auto& wm = moji_wellness::WellnessManager::GetInstance();
        if (wm.GetBreathingSnapshot().active) {
            wm.StopBreathing();
            RefreshWellnessUi();
            ShowNotification("Đã dừng bài tập thở", 2500);
            return true;
        }
        const auto alert = wm.GetActiveAlert();
        if (alert.active) {
            if (alert.kind == moji_wellness::AlertKind::Break) {
                wm.SnoozeBreak(5);
                RefreshWellnessUi();
                ShowNotification("Đã hoãn nhắc nghỉ 5 phút", 2500);
            } else {
                wm.DismissAlert();
                RefreshWellnessUi();
            }
            return true;
        }
        auto& pomodoro = moji_pomodoro::PomodoroManager::GetInstance();
        const auto pomo = pomodoro.GetSnapshot();
        if (pomo.state == moji_pomodoro::State::AwaitingTransition &&
            pomodoro.ConfirmTransition()) {
            wm.SetPomodoroMode(true);
            RefreshWellnessUi();
            ShowNotification("Đã xác nhận: chuyển sang pha tiếp theo", 2500);
            return true;
        }
        return false;
    }

    bool HandleWellnessSecondaryClick(bool long_press) {
        auto& wm = moji_wellness::WellnessManager::GetInstance();
        if (wm.GetBreathingSnapshot().active) {
            wm.StopBreathing();
            RefreshWellnessUi();
            ShowNotification("Đã dừng bài tập thở", 2500);
            return true;
        }
        if (wm.GetActiveAlert().active) {
            wm.DismissAlert();
            RefreshWellnessUi();
            ShowNotification("Đã bỏ qua lời nhắc", 2500);
            return true;
        }
        if (long_press) {
            wm.StartBreathing(0, true);  // Use the user's saved pattern and cycle preference.
            RefreshWellnessUi();
            return true;
        }
        return false;
    }

    void SetWeather(const std::string& city, int temperature_c, int humidity,
                    int wind_kmh, const std::string& condition) {
        DisplayLockGuard lock(this);
        weather_city_ = city;
        weather_temperature_c_ = temperature_c;
        weather_humidity_ = humidity;
        weather_wind_kmh_ = wind_kmh;
        weather_condition_ = condition;
        weather_available_ = true;
        UpdateWeatherLabels();
    }

    void StartWeatherFetchTask() {
        xTaskCreate(
            [](void* arg) {
                auto* self = static_cast<CustomLcdDisplay*>(arg);
                if (moji_weather::WeatherService::GetInstance().FetchWeatherData()) {
                    const auto w = moji_weather::WeatherService::GetInstance().GetWeatherData();
                    if (w.valid) {
                        Application::GetInstance().Schedule([self, w]() {
                            if (self != nullptr) {
                                self->SetWeather(w.city, w.temperature_c, w.humidity,
                                                 w.wind_kmh, w.condition);
                            }
                        });
                    }
                }
                vTaskDelete(nullptr);
            },
            "moji_weather", 6144, this, 3, nullptr);
    }
};
'''

TOOL_METHOD = r'''    // MOJI_SMART_DISPLAY_V2: board-specific MCP tools. Common tools remain upstream.
    // Split into [[gnu::noinline]] helpers so each function stays well below -Werror=frame-larger-than=1536.
    [[gnu::noinline]] void InitializeDisplayTools(McpServer& mcp_server, CustomLcdDisplay* display) {
        mcp_server.AddTool(
            "self.display.set_emotion",
            "Set Moji's expression. Values: neutral, happy, laughing, funny, sad, angry, crying, loving, embarrassed, surprised, shocked, thinking, winking, cool, relaxed, delicious, kissy, confident, sleepy, silly, confused.",
            PropertyList({Property("emotion", kPropertyTypeString)}),
            [display](const PropertyList& properties) -> ToolResult {
                const auto& emotion = properties["emotion"].value<std::string>();
                static constexpr std::array<std::string_view, 21> allowed = {
                    "neutral", "happy", "laughing", "funny", "sad", "angry", "crying",
                    "loving", "embarrassed", "surprised", "shocked", "thinking", "winking",
                    "cool", "relaxed", "delicious", "kissy", "confident", "sleepy", "silly",
                    "confused"
                };
                for (const auto item : allowed) {
                    if (emotion == item) {
                        if (display->SetEmotion(emotion.c_str())) return ReturnValue{true};
                        return std::unexpected(std::string("Emotion resource unavailable: ") + emotion);
                    }
                }
                return std::unexpected(std::string("Unsupported emotion: ") + emotion);
            });

        mcp_server.AddTool(
            "self.display.set_page",
            "Show a Moji dashboard page. Allowed values: analog, digital, lunar, weather, emotion, assistant.",
            PropertyList({Property("page", kPropertyTypeString)}),
            [display](const PropertyList& properties) -> ToolResult {
                const auto& page = properties["page"].value<std::string>();
                if (!display->SetDashboardPage(page)) {
                    return std::unexpected("Invalid page. Use analog, digital, lunar, weather, emotion or assistant.");
                }
                return ReturnValue{true};
            });

        mcp_server.AddTool(
            "self.display.next_page",
            "Switch to the next Moji dashboard page: analog, digital, lunar, weather, emotion.",
            PropertyList(),
            [display](const PropertyList&) -> ToolResult {
                display->NextDashboardPage();
                return ReturnValue{true};
            });

        mcp_server.AddTool(
            "self.display.set_auto_rotate",
            "Enable or disable automatic rotation between Moji dashboard pages. Interval is 10-120 seconds.",
            PropertyList({Property("enabled", kPropertyTypeBoolean),
                          Property("interval_seconds", kPropertyTypeInteger, 20, 10, 120)}),
            [display](const PropertyList& properties) -> ToolResult {
                display->SetAutoRotate(properties["enabled"].value<bool>(),
                                       properties["interval_seconds"].value<int>());
                return ReturnValue{true};
            });

        Property city_property("city", kPropertyTypeString);
        city_property.SetMaxLength(32);
        Property condition_property("condition", kPropertyTypeString);
        condition_property.SetMaxLength(32);
        mcp_server.AddTool(
            "self.display.set_weather",
            "Update the weather dashboard data from Home Assistant or a trusted weather backend. Temperature is Celsius, wind is km/h, humidity is percent. Call self.display.set_page with page=weather to show it.",
            PropertyList({city_property, Property("temperature_c", kPropertyTypeInteger, -40, 60),
                          Property("humidity", kPropertyTypeInteger, 0, 100),
                          Property("wind_kmh", kPropertyTypeInteger, 0, 250), condition_property}),
            [display](const PropertyList& properties) -> ToolResult {
                display->SetWeather(properties["city"].value<std::string>(),
                                    properties["temperature_c"].value<int>(),
                                    properties["humidity"].value<int>(),
                                    properties["wind_kmh"].value<int>(),
                                    properties["condition"].value<std::string>());
                return ReturnValue{true};
            });
    }

    [[gnu::noinline]] void InitializeWeatherTools(McpServer& mcp_server, CustomLcdDisplay* display) {
        Property weather_city_prop("city", kPropertyTypeString);
        weather_city_prop.SetMaxLength(48);
        mcp_server.AddTool(
            "self.weather.set_city",
            "Set the OpenWeatherMap city name (e.g. Hanoi, Ho Chi Minh, Da Nang) and fetch live weather.",
            PropertyList({weather_city_prop}),
            [display](const PropertyList& properties) -> ToolResult {
                const auto& city = properties["city"].value<std::string>();
                if (city.empty()) {
                    return std::unexpected("City name cannot be empty.");
                }
                moji_weather::WeatherService::GetInstance().SetCity(city);
                display->StartWeatherFetchTask();
                return ReturnValue{true};
            });

        mcp_server.AddTool(
            "self.weather.refresh",
            "Refresh live OpenWeatherMap weather data for the current city.",
            PropertyList(),
            [display](const PropertyList&) -> ToolResult {
                moji_weather::WeatherService::GetInstance().ForceRefresh();
                display->StartWeatherFetchTask();
                return ReturnValue{true};
            });
    }

    [[gnu::noinline]] void InitializeMediaTools(McpServer& mcp_server) {
        moji_media::MojiMediaPlayer::GetInstance().Initialize();

        Property song_prop("song_name", kPropertyTypeString);
        song_prop.SetMaxLength(96);
        Property artist_prop("artist_name", kPropertyTypeString, std::string(""));
        artist_prop.SetMaxLength(64);
        mcp_server.AddTool(
            "self.music.play_song",
            "Stream and play a song online by song_name and optional artist_name.",
            PropertyList({song_prop, artist_prop}),
            [](const PropertyList& properties) -> ToolResult {
                const auto& song = properties["song_name"].value<std::string>();
                const auto& artist = properties["artist_name"].value<std::string>();
                if (song.empty()) {
                    return std::unexpected("song_name cannot be empty.");
                }
                if (!moji_media::MojiMediaPlayer::GetInstance().PlaySong(song, artist)) {
                    return std::unexpected("Failed to play song: " + song);
                }
                return ReturnValue{true};
            });

        mcp_server.AddTool(
            "self.music.stop",
            "Stop online music playback.",
            PropertyList(),
            [](const PropertyList&) -> ToolResult {
                moji_media::MojiMediaPlayer::GetInstance().Stop();
                return ReturnValue{true};
            });

        Property station_prop("station", kPropertyTypeString);
        station_prop.SetMaxLength(128);
        mcp_server.AddTool(
            "self.radio.play",
            "Play a Vietnamese VOV radio station (e.g. VOV1, VOV2, VOV3, VOV5, VOV_GT_HN, VOV_GT_HCM, VOV_MEKONG) or custom AAC stream URL.",
            PropertyList({station_prop}),
            [](const PropertyList& properties) -> ToolResult {
                const auto& station = properties["station"].value<std::string>();
                if (!moji_media::MojiMediaPlayer::GetInstance().PlayRadio(station)) {
                    return std::unexpected("Radio station unavailable: " + station);
                }
                return ReturnValue{true};
            });

        mcp_server.AddTool(
            "self.radio.stop",
            "Stop radio playback.",
            PropertyList(),
            [](const PropertyList&) -> ToolResult {
                moji_media::MojiMediaPlayer::GetInstance().Stop();
                return ReturnValue{true};
            });

        mcp_server.AddTool(
            "self.radio.list_stations",
            "List available Vietnamese VOV radio stations.",
            PropertyList(),
            [](const PropertyList&) -> ToolResult {
                const auto stations = moji_media::MojiMediaPlayer::GetInstance().GetStationList();
                std::string joined;
                for (size_t i = 0; i < stations.size(); ++i) {
                    if (i > 0) joined += "\n";
                    joined += stations[i];
                }
                return ReturnValue{joined};
            });
    }

    [[gnu::noinline]] void InitializeWellnessTools(McpServer& mcp_server, CustomLcdDisplay* display) {
        Property break_action_prop("action", kPropertyTypeString, std::string("configure"));
        break_action_prop.SetMaxLength(24);
        mcp_server.AddTool(
            "self.wellness.set_break",
            "Configure Smart Break Reminder (interval_minutes: 1-120, e.g. 15, 30, 45, 60) or handle an active break alert (action: configure, snooze, dismiss, status).",
            PropertyList({break_action_prop,
                          Property("enabled", kPropertyTypeBoolean, true),
                          Property("interval_minutes", kPropertyTypeInteger, 30, 1, 120),
                          Property("snooze_minutes", kPropertyTypeInteger, 5, 1, 30)}),
            [display](const PropertyList& properties) -> ToolResult {
                const auto& action = properties["action"].value<std::string>();
                auto& wm = moji_wellness::WellnessManager::GetInstance();
                if (action == "status") {
                    return ReturnValue{wm.BuildStatusSummary()};
                }
                if (action == "snooze") {
                    wm.SnoozeBreak(properties["snooze_minutes"].value<int>());
                    display->RefreshWellnessUi();
                    return ReturnValue{true};
                }
                if (action == "dismiss") {
                    wm.DismissAlert();
                    display->RefreshWellnessUi();
                    return ReturnValue{true};
                }
                if (action == "configure") {
                    const bool enabled = properties["enabled"].value<bool>();
                    const int interval = properties["interval_minutes"].value<int>();
                    wm.SetBreakReminder(enabled, interval);
                    display->RefreshWellnessUi();
                    char note[48];
                    if (enabled) {
                        std::snprintf(note, sizeof(note), "Nhắc nghỉ mỗi %d phút", interval);
                    } else {
                        std::snprintf(note, sizeof(note), "Đã tắt nhắc nghỉ");
                    }
                    display->ShowNotification(note, 3000);
                    return ReturnValue{wm.BuildStatusSummary()};
                }
                return std::unexpected("Invalid action. Use configure, snooze, dismiss, or status.");
            });

        Property daily_type_prop("type", kPropertyTypeString, std::string("all"));
        daily_type_prop.SetMaxLength(16);
        mcp_server.AddTool(
            "self.wellness.set_daily",
            "Configure Daily Wellness Reminders (type: water, move, eyes, breathing, focus, all, quiet_hours) or timezone GMT offset (type: timezone, value1: 7 for Vietnam). Breathing reminders are opt-in; interval_minutes defaults to 60.",
            PropertyList({daily_type_prop,
                          Property("enabled", kPropertyTypeBoolean, true),
                          Property("interval_minutes", kPropertyTypeInteger, 0, 0, 360),
                          Property("value1", kPropertyTypeInteger, 7, -12, 23),
                          Property("value2", kPropertyTypeInteger, 7, 0, 23)}),
            [display](const PropertyList& properties) -> ToolResult {
                const auto& type = properties["type"].value<std::string>();
                if (type == "timezone") {
                    display->SetTimezoneOffsetHours(properties["value1"].value<int>());
                    return ReturnValue{true};
                }
                auto& wm = moji_wellness::WellnessManager::GetInstance();
                if (!wm.ConfigureDaily(type,
                                       properties["enabled"].value<bool>(),
                                       properties["interval_minutes"].value<int>(),
                                       properties["value1"].value<int>(),
                                       properties["value2"].value<int>())) {
                    return std::unexpected("Unsupported type. Use water, move, eyes, breathing, focus, all, quiet_hours, or timezone.");
                }
                return ReturnValue{wm.BuildStatusSummary()};
            });
    }

    [[gnu::noinline]] void InitializeBreathingAndReminderTools(McpServer& mcp_server, CustomLcdDisplay* display) {
        Property breath_action_prop("action", kPropertyTypeString, std::string("start"));
        breath_action_prop.SetMaxLength(16);
        Property breath_pattern_prop("pattern", kPropertyTypeString, std::string(""));
        breath_pattern_prop.SetMaxLength(32);
        mcp_server.AddTool(
            "self.wellness.breathing",
            "Control Breathing Coach (action: start, stop, list). Beginner 2-phase: 4-4, 4-6, 4-8, 5-5. Intermediate 4-phase: 4-4-4-4, 4-4-6-2, 4-2-6-2. Yoga/Pranayama: nadi-shodhana (alternate nostril, 6 half-cycles), ujjayi (ocean breath), bhramari (humming exhale), dirga (three-part breath). cycles: 1-20 (0=preset default). Advanced ratios (4-7-8, 6-2-8-2, 6-6-6-6 or custom phases) require advanced=true. Use comfortable breathing; stop if dizzy or uncomfortable.",
            PropertyList({breath_action_prop, breath_pattern_prop,
                          Property("cycles", kPropertyTypeInteger, 0, 0, 20),
                          Property("inhale_seconds", kPropertyTypeInteger, 0, 0, 30),
                          Property("hold_after_inhale", kPropertyTypeInteger, 0, 0, 30),
                          Property("exhale_seconds", kPropertyTypeInteger, 0, 0, 30),
                          Property("hold_after_exhale", kPropertyTypeInteger, 0, 0, 30),
                          Property("advanced", kPropertyTypeBoolean, false),
                          Property("sound", kPropertyTypeBoolean, true)}),
            [display](const PropertyList& properties) -> ToolResult {
                const auto& action = properties["action"].value<std::string>();
                auto& wm = moji_wellness::WellnessManager::GetInstance();
                if (action == "stop") {
                    wm.StopBreathing();
                    display->RefreshWellnessUi();
                    return ReturnValue{true};
                }
                if (action == "list") {
                    return ReturnValue{wm.ListBreathingPresets(properties["advanced"].value<bool>())};
                }
                if (action == "start") {
                    std::string err;
                    if (!wm.StartBreathingFromRequest(
                            properties["pattern"].value<std::string>(),
                            properties["cycles"].value<int>(),
                            properties["inhale_seconds"].value<int>(),
                            properties["hold_after_inhale"].value<int>(),
                            properties["exhale_seconds"].value<int>(),
                            properties["hold_after_exhale"].value<int>(),
                            properties["advanced"].value<bool>(),
                            properties["sound"].value<bool>(),
                            &err)) {
                        return std::unexpected(err);
                    }
                    display->RefreshWellnessUi();
                    return ReturnValue{wm.BuildStatusSummary()};
                }
                return std::unexpected("Invalid action. Use start, stop, or list.");
            });

        Property rem_action_prop("action", kPropertyTypeString, std::string("create"));
        rem_action_prop.SetMaxLength(16);
        Property rem_title_prop("title", kPropertyTypeString, std::string(""));
        rem_title_prop.SetMaxLength(96);
        Property rem_time_prop("at_time", kPropertyTypeString, std::string(""));
        rem_time_prop.SetMaxLength(16);
        mcp_server.AddTool(
            "self.reminder.manage",
            "Create, list, delete, or clear scheduled reminders (by delay_minutes or at_time HH:MM in the device timezone). Reminders are queued during quiet hours or Breathing Coach and delivered when available; the device displays an alert and notification sound (not spoken TTS).",
            PropertyList({rem_action_prop, rem_title_prop,
                          Property("delay_minutes", kPropertyTypeInteger, 0, 0, 1440),
                          rem_time_prop,
                          Property("repeat_daily", kPropertyTypeBoolean, false),
                          Property("id", kPropertyTypeInteger, 0, 0, 100000)}),
            [display](const PropertyList& properties) -> ToolResult {
                const auto& action = properties["action"].value<std::string>();
                auto& wm = moji_wellness::WellnessManager::GetInstance();
                if (action == "list") {
                    return ReturnValue{wm.BuildStatusSummary()};
                }
                if (action == "clear_all") {
                    wm.ClearAllCustomReminders();
                    return ReturnValue{true};
                }
                if (action == "delete") {
                    const int id = properties["id"].value<int>();
                    if (!wm.DeleteCustomReminder(id)) {
                        return std::unexpected("Reminder ID not found.");
                    }
                    return ReturnValue{true};
                }
                if (action == "create") {
                    int created_id = 0;
                    std::string err;
                    if (!wm.CreateCustomReminder(properties["title"].value<std::string>(),
                                                 properties["delay_minutes"].value<int>(),
                                                 properties["at_time"].value<std::string>(),
                                                 properties["repeat_daily"].value<bool>(),
                                                 &created_id, &err)) {
                        return std::unexpected(err);
                    }
                    display->RefreshWellnessUi();
                    return ReturnValue{std::string("Created reminder #") + std::to_string(created_id)};
                }
                return std::unexpected("Invalid action. Use create, list, delete, or clear_all.");
            });
    }

    [[gnu::noinline]] void InitializePomodoroTools(McpServer& mcp_server, CustomLcdDisplay* display) {
        Property action_prop("action", kPropertyTypeString, std::string("status"));
        action_prop.SetMaxLength(16);
        Property task_prop("task", kPropertyTypeString, std::string(""));
        task_prop.SetMaxLength(48);
        mcp_server.AddTool(
            "self.pomodoro.control",
            "Control Moji Pomodoro (action: start, pause, resume, confirm, stop, reset, status). Defaults: Focus 25m, short break 5m, long break 15m after 4 completed focus sessions. Phase transitions require manual BOOT/MCP confirmation. Breathing Coach is suggested during breaks but never auto-started. Optional task label up to 48 characters.",
            PropertyList({action_prop, task_prop}),
            [display](const PropertyList& properties) -> ToolResult {
                const auto& action = properties["action"].value<std::string>();
                auto& pomodoro = moji_pomodoro::PomodoroManager::GetInstance();
                auto& wellness = moji_wellness::WellnessManager::GetInstance();
                bool ok = true;
                std::string note;

                if (action == "start") {
                    ok = pomodoro.Start(properties["task"].value<std::string>());
                    if (!ok) return std::unexpected("Pomodoro is already active. Use pause, resume, confirm or stop.");
                    wellness.SetPomodoroMode(true);
                    note = "Đã bắt đầu phiên Focus 25 phút.";
                } else if (action == "pause") {
                    ok = pomodoro.Pause();
                    if (!ok) return std::unexpected("Pomodoro is not running.");
                    note = "Đã tạm dừng Pomodoro.";
                } else if (action == "resume") {
                    ok = pomodoro.Resume();
                    if (!ok) return std::unexpected("Pomodoro is not paused.");
                    note = "Đã tiếp tục Pomodoro.";
                } else if (action == "confirm") {
                    ok = pomodoro.ConfirmTransition();
                    if (!ok) return std::unexpected("Pomodoro is not waiting for a manual phase confirmation.");
                    wellness.SetPomodoroMode(true);
                    note = "Đã xác nhận chuyển pha Pomodoro.";
                } else if (action == "stop") {
                    ok = pomodoro.Stop();
                    if (!ok) return std::unexpected("Pomodoro is already idle.");
                    wellness.SetPomodoroMode(false);
                    note = "Đã dừng Pomodoro.";
                } else if (action == "reset") {
                    if (pomodoro.GetSnapshot().state != moji_pomodoro::State::Idle) {
                        return std::unexpected("Stop Pomodoro before resetting statistics.");
                    }
                    pomodoro.ResetStatistics();
                    note = "Đã đặt lại thống kê Pomodoro.";
                } else if (action == "status") {
                    return ReturnValue{pomodoro.BuildStatusSummary()};
                } else {
                    return std::unexpected("Invalid action. Use start, pause, resume, confirm, stop, reset or status.");
                }

                display->RefreshWellnessUi();
                if (!note.empty()) display->ShowNotification(note.c_str(), 3000);
                return ReturnValue{pomodoro.BuildStatusSummary()};
            });
    }

    void InitializeTools() {
        auto& mcp_server = McpServer::GetInstance();
        auto* display = static_cast<CustomLcdDisplay*>(GetDisplay());
        if (display == nullptr) {
            ESP_LOGW(TAG, "Moji display is not ready; dashboard tools were not registered");
            return;
        }
        InitializeDisplayTools(mcp_server, display);
        InitializeWeatherTools(mcp_server, display);
        InitializeMediaTools(mcp_server);
        InitializeWellnessTools(mcp_server, display);
        InitializeBreathingAndReminderTools(mcp_server, display);
        InitializePomodoroTools(mcp_server, display);
    }
'''


def matching_brace(text: str, open_pos: int) -> int:
    depth = 0
    state = "code"
    quote = ""
    i = open_pos
    while i < len(text):
        ch = text[i]
        nxt = text[i + 1] if i + 1 < len(text) else ""
        if state == "line":
            if ch == "\n":
                state = "code"
        elif state == "block":
            if ch == "*" and nxt == "/":
                state = "code"
                i += 1
        elif state == "string":
            if ch == "\\":
                i += 1
            elif ch == quote:
                state = "code"
        else:
            if ch == "/" and nxt == "/":
                state = "line"
                i += 1
            elif ch == "/" and nxt == "*":
                state = "block"
                i += 1
            elif ch in ('"', "'"):
                state = "string"
                quote = ch
            elif ch == "{":
                depth += 1
            elif ch == "}":
                depth -= 1
                if depth == 0:
                    return i
        i += 1
    raise RuntimeError("Unbalanced braces while patching C++ source")


def add_includes(text: str) -> str:
    required = [
        '#include "mcp_server.h"',
        '#include "assets/lang_config.h"',
        '#include "lvgl_theme.h"',
        '#include "settings.h"',
        '#include "lunar_calendar.h"',
        '#include "moji_fonts.h"',
        '#include "moji_weather.h"',
        '#include "moji_media_player.h"',
        '#include "moji_wellness.h"',
        '#include "moji_pomodoro.h"',
        "#include <freertos/FreeRTOS.h>",
        "#include <freertos/task.h>",
        "#include <lvgl.h>",
        "#include <algorithm>",
        "#include <array>",
        "#include <cmath>",
        "#include <cstdio>",
        "#include <cstdlib>",
        "#include <cstring>",
        "#include <ctime>",
        "#include <cstdint>",
        "#include <deque>",
        "#include <mutex>",
        "#include <string>",
        "#include <string_view>",
        '#include "moji_voice_assets.h"',
    ]
    missing = [line for line in required if not re.search(r"^\s*" + re.escape(line) + r"\s*$", text, re.M)]
    if not missing:
        return text
    lines = text.splitlines()
    include_positions = [i for i, line in enumerate(lines) if re.match(r"\s*#\s*include\b", line)]
    if include_positions:
        pos = include_positions[-1] + 1
        lines[pos:pos] = missing
    else:
        lines[0:0] = missing + [""]
    return "\n".join(lines) + ("\n" if text.endswith("\n") else "")


BOARD_PROFILES = {
    "movecall/moji-esp32s3": {
        "board_class": "MovecallMojiESP32S3",
        "source_candidates": ("movecall_moji_esp32s3.cc", "moji.cc"),
    },
    "quandong/esp32-s3-spi-2.8": {
        "board_class": "QuandongS3DevBoard",
        "source_candidates": ("quandong_s3_dev_board.cc",),
    },
}


def replace_display_class(text: str, board_class: str) -> str:
    match = re.search(r"\bclass\s+CustomLcdDisplay\s*:\s*public\s+SpiLcdDisplay\s*\{", text)
    if match:
        open_pos = text.find("{", match.start())
        close_pos = matching_brace(text, open_pos)
        semi_pos = close_pos + 1
        while semi_pos < len(text) and text[semi_pos].isspace():
            semi_pos += 1
        if semi_pos >= len(text) or text[semi_pos] != ";":
            raise RuntimeError("Could not find end of CustomLcdDisplay declaration")
        return text[:match.start()] + CUSTOM_DISPLAY_CLASS + text[semi_pos + 1:]

    board_match = re.search(rf"\bclass\s+{re.escape(board_class)}\s*:\s*public\s+WifiBoard\s*\{{", text)
    if not board_match:
        raise RuntimeError(f"Could not find board class {board_class} to insert CustomLcdDisplay")
    return text[:board_match.start()] + CUSTOM_DISPLAY_CLASS + "\n\n" + text[board_match.start():]


def patch_buttons(text: str) -> str:
    match = re.search(r"\bvoid\s+InitializeButtons\s*\(\s*\)\s*\{", text)
    if not match:
        raise RuntimeError("Could not find InitializeButtons() in board source")
    open_pos = text.find("{", match.start())
    close_pos = matching_brace(text, open_pos)
    new_buttons = r'''void InitializeButtons() {
        boot_button_.OnClick([this]() {
            auto& wm = moji_wellness::WellnessManager::GetInstance();
            const auto pomo_state =
                moji_pomodoro::PomodoroManager::GetInstance().GetSnapshot().state;
            if (wm.GetBreathingSnapshot().active || wm.GetActiveAlert().active ||
                pomo_state == moji_pomodoro::State::AwaitingTransition) {
                Application::GetInstance().Schedule([this]() {
                    auto* display = static_cast<CustomLcdDisplay*>(GetDisplay());
                    if (display != nullptr) {
                        display->HandleWellnessPrimaryClick();
                    }
                });
                return;
            }
            if (moji_media::MojiMediaPlayer::GetInstance().IsPlaying()) {
                moji_media::MojiMediaPlayer::GetInstance().Stop();
                return;
            }
            auto& app = Application::GetInstance();
            if (app.GetDeviceState() == kDeviceStateStarting) {
                EnterWifiConfigMode();
                return;
            }
            app.ToggleChatState();
        });
        boot_button_.OnDoubleClick([this]() {
            Application::GetInstance().Schedule([this]() {
                auto* display = static_cast<CustomLcdDisplay*>(GetDisplay());
                if (display != nullptr) {
                    if (!display->HandleWellnessSecondaryClick(false)) {
                        display->NextDashboardPage();
                    }
                }
            });
        });
        boot_button_.OnLongPress([this]() {
            Application::GetInstance().Schedule([this]() {
                auto* display = static_cast<CustomLcdDisplay*>(GetDisplay());
                if (display != nullptr) {
                    display->HandleWellnessSecondaryClick(true);
                }
            });
        });
    }'''
    return text[:match.start()] + new_buttons + text[close_pos + 1:]


def insert_board_tools(text: str, board_class: str) -> str:
    board_match = re.search(rf"\bclass\s+{re.escape(board_class)}\s*:\s*public\s+WifiBoard\s*\{{", text)
    if not board_match:
        raise RuntimeError(f"Could not find {board_class} board class")
    class_open = text.find("{", board_match.start())
    class_close = matching_brace(text, class_open)
    board_text = text[class_open + 1:class_close]
    if MARKER in board_text:
        return text

    public_match = re.search(r"\bpublic\s*:", board_text)
    if not public_match:
        raise RuntimeError(f"Could not find public section in {board_class} board class")
    insert_at = class_open + 1 + public_match.start()
    text = text[:insert_at] + "\n" + TOOL_METHOD + "\n" + text[insert_at:]

    ctor_match = re.search(
        rf"\b{re.escape(board_class)}\s*\(\s*\)\s*:\s*boot_button_\s*\(\s*BOOT_BUTTON_GPIO\s*\)\s*\{{",
        text,
    )
    if not ctor_match:
        raise RuntimeError(f"Could not locate {board_class} constructor")
    ctor_open = text.find("{", ctor_match.start())
    ctor_close = matching_brace(text, ctor_open)
    ctor_body = text[ctor_open + 1:ctor_close]
    call_anchor = "InitializeButtons();"
    if call_anchor not in ctor_body:
        raise RuntimeError(f"Could not find InitializeButtons() in {board_class} constructor")
    if "InitializeTools();" not in ctor_body:
        absolute = ctor_open + 1 + ctor_body.index(call_anchor) + len(call_anchor)
        text = text[:absolute] + "\n        InitializeTools();" + text[absolute:]
    return text


def copy_support_files(board_dir: Path) -> None:
    patch_dir = Path(__file__).resolve().parent
    fonts_dir = patch_dir / "fonts"
    if not fonts_dir.is_dir():
        raise RuntimeError(f"Vietnamese font assets directory not found: {fonts_dir}")
    for src in sorted(fonts_dir.iterdir()):
        if src.is_file() and src.suffix in {".c", ".h"}:
            shutil.copy2(src, board_dir / src.name)
    for hdr_name in ("lunar_calendar.h", "moji_weather.h", "moji_media_player.h", "moji_wellness.h", "moji_pomodoro.h"):
        hdr_path = patch_dir / hdr_name
        if not hdr_path.is_file():
            raise RuntimeError(f"Required Moji header not found: {hdr_path}")
        shutil.copy2(hdr_path, board_dir / hdr_name)

    # Generate original chimes before CMake performs file(GLOB) over EMBED_FILES.
    common_source = patch_dir / "sounds" / "common"
    common_source.mkdir(parents=True, exist_ok=True)
    generator = patch_dir / "generate_moji_chimes.py"
    if not generator.is_file():
        raise RuntimeError(f"Moji chime generator not found: {generator}")
    subprocess.run(
        [sys.executable, str(generator), "--output-dir", str(common_source)],
        check=True,
    )

    # Copy embedded Opus reminder assets before CMake collects EMBED_FILES.
    main_dir = board_dir.parents[2]
    common_target = main_dir / "assets" / "common"
    common_target.mkdir(parents=True, exist_ok=True)
    if common_source.is_dir():
        for asset in sorted(common_source.glob("*.ogg")):
            shutil.copy2(asset, common_target / asset.name)

    voice_source = patch_dir / "sounds" / "vi-VN"
    voice_target = main_dir / "assets" / "locales" / "vi-VN"
    voice_target.mkdir(parents=True, exist_ok=True)
    if voice_source.is_dir():
        for asset in sorted(voice_source.glob("*.ogg")):
            shutil.copy2(asset, voice_target / asset.name)

    # Generate a safe adapter: voice constants exist only when the matching
    # Vietnamese OGG files were actually supplied by the TTS asset pipeline.
    voice_map = {
        "Break": "moji_voice_break.ogg",
        "Water": "moji_voice_water.ogg",
        "Move": "moji_voice_move.ogg",
        "Eyes": "moji_voice_eyes.ogg",
        "Breathing": "moji_voice_breathing.ogg",
        "Focus": "moji_voice_focus.ogg",
        "Custom": "moji_voice_custom.ogg",
    }
    voice_lines = [
        "#pragma once",
        "#include <string_view>",
        '#include "assets/lang_config.h"',
        '#include "moji_wellness.h"',
        "namespace moji_voice_assets {",
        "inline std::string_view ForAlert(moji_wellness::AlertKind kind) {",
        "    switch (kind) {",
    ]
    for kind, filename in voice_map.items():
        if (voice_source / filename).is_file():
            constant = "OGG_" + Path(filename).stem.upper()
            voice_lines.append(
                f"        case moji_wellness::AlertKind::{kind}: return Lang::Sounds::{constant};"
            )
    voice_lines += [
        "        default: return {};",
        "    }",
        "}",
        "inline std::string_view ForPomodoro() {",
    ]
    if (voice_source / "moji_voice_pomodoro.ogg").is_file():
        voice_lines.append("    return Lang::Sounds::OGG_MOJI_VOICE_POMODORO;")
    else:
        voice_lines.append("    return {};")
    voice_lines += ["}", "}  // namespace moji_voice_assets", ""]
    (board_dir / "moji_voice_assets.h").write_text("\n".join(voice_lines), encoding="utf-8")


def patch_ota_utc(repo: Path) -> None:
    ota_path = repo / "main" / "ota.cc"
    if not ota_path.is_file():
        raise RuntimeError(f"Expected ota.cc not found: {ota_path}")
    text = ota_path.read_text(encoding="utf-8")
    utc_marker = "MOJI_UTC_TIME_FIX"
    if utc_marker in text:
        print(f"[skip] UTC clock fix already present: {ota_path}")
        return
    pattern = re.compile(
        r"(?P<indent>[ \t]*)//[^\n]*\n"
        r"(?P=indent)if\s*\(\s*cJSON_IsNumber\s*\(\s*timezone_offset\s*\)\s*\)\s*\{\s*\n"
        r"[^\n]*ts\s*\+=\s*\(\s*timezone_offset->valueint\s*\*\s*60\s*\*\s*1000\s*\)\s*;[^\n]*\n"
        r"(?P=indent)\}"
    )
    match = pattern.search(text)
    if not match:
        raise RuntimeError(f"Could not find timezone_offset shift block in {ota_path}")
    indent = match.group("indent")
    replacement = (
        f"{indent}// {utc_marker}: keep system clock in UTC; POSIX TZ (default ICT-7) handles local time\n"
        f"{indent}(void)timezone_offset;"
    )
    ota_path.write_text(text[:match.start()] + replacement + text[match.end():], encoding="utf-8")
    print(f"[patched] UTC clock fix in {ota_path}")



def patch_listening_idle_timeout_30s(repo: Path) -> None:
    """Close AutoStop listening after 30s on initial wake, or 8s after an AI reply.

    The shorter post-reply window begins only after reply playback has drained.
    This is separate from Protocol::IsTimeout(), the audio-channel health check.
    """
    header_path = repo / "main" / "application.h"
    source_path = repo / "main" / "application.cc"
    if not header_path.is_file() or not source_path.is_file():
        raise RuntimeError("Expected application.h/application.cc for Moji listening timeout patch")

    marker = "MOJI_LISTENING_IDLE_TIMEOUT_30S"
    header_text = header_path.read_text(encoding="utf-8")
    source_text = source_path.read_text(encoding="utf-8")
    if marker in header_text and marker in source_text:
        print("[skip] 30s no-speech timeout already present")
        return
    if marker in header_text or marker in source_text:
        raise RuntimeError("Partial 30s listening-timeout patch detected; refusing an unsafe re-patch")

    if "#include <atomic>" not in header_text:
        include_anchor = "#include <cstdint>\n"
        if include_anchor not in header_text:
            raise RuntimeError("Could not find cstdint include in application.h")
        header_text = header_text.replace(include_anchor, include_anchor + "#include <atomic>\n", 1)

    field_anchor = (
        "    bool pending_listening_start_ = false;  // Waiting for playback to drain before starting listening (auto mode)\n"
    )
    if header_text.count(field_anchor) != 1:
        raise RuntimeError("Could not locate pending_listening_start_ in application.h")
    header_text = header_text.replace(
        field_anchor,
        field_anchor
        + "    // " + marker + ": expire only the no-user-speech wait, not ASR/LLM/TTS processing.\n"
        + "    bool moji_listening_timeout_active_ = false;\n"
        + "    bool moji_listening_timeout_pending_ = false;\n"
        + "    int moji_listening_timeout_seconds_ = 30;\n"
        + "    DeviceState moji_last_handled_state_ = kDeviceStateUnknown;\n"
        + "    bool moji_post_reply_listening_ = false;\n"
        + "    std::atomic<bool> moji_listening_input_detected_{false};\n",
        1,
    )

    def replace_once(text: str, old: str, new: str, description: str) -> str:
        count = text.count(old)
        if count != 1:
            raise RuntimeError(f"Could not uniquely patch {description} (found {count})")
        return text.replace(old, new, 1)

    source_text = replace_once(
        source_text,
        """    callbacks.on_vad_change = [this](bool speaking) {
        xEventGroupSetBits(event_group_, MAIN_EVENT_VAD_CHANGE);
    };""",
        """    callbacks.on_vad_change = [this](bool speaking) {
        // VAD callbacks are edge-triggered, so latch only speech that begins after
        // the listening prompt has drained. This is a short queue-state check on VAD edges,
        // not per-frame work; display/protocol actions stay in the 1Hz application loop.
        if (speaking && GetDeviceState() == kDeviceStateListening &&
            audio_service_.IsPlaybackIdle()) {
            moji_listening_input_detected_.store(true, std::memory_order_relaxed);
        }
        xEventGroupSetBits(event_group_, MAIN_EVENT_VAD_CHANGE);
    };""",
        "VAD callback",
    )

    source_text = replace_once(
        source_text,
        """    DeviceState new_state = state_machine_.GetState();
    clock_ticks_ = 0;""",
        """    DeviceState new_state = state_machine_.GetState();
    moji_post_reply_listening_ =
        (new_state == kDeviceStateListening && moji_last_handled_state_ == kDeviceStateSpeaking);
    moji_last_handled_state_ = new_state;
    clock_ticks_ = 0;
    moji_listening_timeout_active_ = false;
    moji_listening_timeout_pending_ = false;
    moji_listening_input_detected_.store(false, std::memory_order_relaxed);""",
        "state-change timeout reset",
    )

    source_text = replace_once(
        source_text,
        """    if (GetDeviceState() != kDeviceStateListening) {
        return;
    }

    // Send the start listening command""",
        """    if (GetDeviceState() != kDeviceStateListening) {
        return;
    }

    // Start a 30-second no-speech window only for AutoStop mode. If the listening
    // prompt is played, begin counting after its playback queue has drained.
    const bool prompt_will_play = play_popup_on_listening_;
    moji_listening_timeout_seconds_ = moji_post_reply_listening_ ? 8 : 30;
    moji_listening_input_detected_.store(false, std::memory_order_relaxed);
    moji_listening_timeout_active_ =
        (listening_mode_ == kListeningModeAutoStop) && !prompt_will_play;
    moji_listening_timeout_pending_ =
        (listening_mode_ == kListeningModeAutoStop) && prompt_will_play;
    clock_ticks_ = 0;

    // Send the start listening command""",
        "StartListeningAudio timeout start",
    )

    source_text = replace_once(
        source_text,
        """        if (bits & MAIN_EVENT_CLOCK_TICK) {
            clock_ticks_++;
            auto display = Board::GetInstance().GetDisplay();
            display->UpdateStatusBar();""",
        """        if (bits & MAIN_EVENT_CLOCK_TICK) {
            clock_ticks_++;
            auto display = Board::GetInstance().GetDisplay();

            // MOJI_LISTENING_IDLE_TIMEOUT_30S: start the countdown after the prompt drains.
            // Do this on the application loop, not in the real-time audio callback.
            if (moji_listening_timeout_pending_ &&
                GetDeviceState() == kDeviceStateListening &&
                audio_service_.IsPlaybackIdle()) {
                moji_listening_timeout_pending_ = false;
                moji_listening_timeout_active_ = true;
                // Preserve any VAD edge that arrived after playback drained but
                // before this once-per-second timer observed the drained queue.
                clock_ticks_ = 0;
            }

            // This timeout only waits for a new utterance; it never caps server response
            // time or interrupts speech/ASR/LLM/TTS processing.
            if (moji_listening_timeout_active_ &&
                listening_mode_ == kListeningModeAutoStop &&
                GetDeviceState() == kDeviceStateListening &&
                !moji_listening_input_detected_.load(std::memory_order_relaxed) &&
                clock_ticks_ >= moji_listening_timeout_seconds_) {
                moji_listening_timeout_active_ = false;
                ESP_LOGI(TAG, "No user speech within %d seconds; closing listening session",
                         moji_listening_timeout_seconds_);
                display->ShowNotification("Đã kết thúc lượt nghe", 2000);
                if (protocol_ != nullptr) {
                    protocol_->CloseAudioChannel();
                } else {
                    SetDeviceState(kDeviceStateIdle);
                }
            }

            display->UpdateStatusBar();""",
        "30-second clock-tick timeout",
    )

    header_path.write_text(header_text, encoding="utf-8")
    source_path.write_text(source_text, encoding="utf-8")
    print("[patched] 30s initial-wake / 8s post-reply no-speech timeout")



def patch_board_source(path: Path, board: str, board_class: str) -> None:
    copy_support_files(path.parent)
    text = path.read_text(encoding="utf-8")
    if MARKER in text:
        print(f"[skip] Smart Display V2 overlay already present: {path}")
        return

    text = replace_display_class(text, board_class)
    text = add_includes(text)
    old_ctor = "display_ = new SpiLcdDisplay("
    if old_ctor not in text:
        raise RuntimeError(f"Could not locate upstream SpiLcdDisplay constructor in {board} source")
    text = text.replace(old_ctor, "display_ = new CustomLcdDisplay(", 1)
    text = patch_buttons(text)
    text = insert_board_tools(text, board_class)
    path.write_text(text, encoding="utf-8")
    print(f"[patched] {board} Smart Display V2 (HoangDao + Lunar + VI fonts + Emotion + Media): {path}")


def main() -> int:
    parser = argparse.ArgumentParser(description="Apply Moji Smart Display V2 overlay to XiaoZhi v2.6.0")
    parser.add_argument("repo", help="Path to xiaozhi-esp32 repository")
    parser.add_argument(
        "--board",
        default="movecall/moji-esp32s3",
        choices=sorted(BOARD_PROFILES),
        help="Target board directory under main/boards/",
    )
    args = parser.parse_args()

    repo = Path(args.repo).resolve()
    board = args.board
    profile = BOARD_PROFILES[board]
    board_dir = repo / "main" / "boards" / Path(board)
    if not board_dir.is_dir() or not (board_dir / "config.json").is_file():
        raise RuntimeError(f"Not a valid board source tree: {board_dir}")
    candidates = [board_dir / name for name in profile["source_candidates"]]
    source = next((p for p in candidates if p.is_file()), None)
    if source is None:
        matches = list(board_dir.glob("*.cc"))
        if len(matches) == 1:
            source = matches[0]
    if source is None:
        raise RuntimeError(f"Could not identify board .cc file in {board_dir}")
    patch_ota_utc(repo)
    patch_listening_idle_timeout_30s(repo)
    patch_board_source(source, board, profile["board_class"])
    return 0


if __name__ == "__main__":
    try:
        raise SystemExit(main())
    except Exception as exc:
        print(f"PATCH ERROR: {exc}", file=sys.stderr)
        raise SystemExit(1)
