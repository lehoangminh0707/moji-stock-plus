#pragma once

#include "board.h"
#include "settings.h"

#include <cJSON.h>
#include <esp_log.h>
#include <esp_timer.h>
#include <wifi_manager.h>

#include <atomic>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <mutex>
#include <string>
#include <sys/time.h>

namespace moji_weather {

inline constexpr const char* kTag = "MojiWeather";
inline constexpr const char* kDefaultApiKey = "ae8d3c2fda691593ce3e84472ef25784";
inline constexpr const char* kDefaultCity = "Ho Chi Minh";
inline constexpr int64_t kUpdateIntervalUs = 30LL * 60LL * 1000000LL;

struct WeatherData {
    std::string city;
    std::string condition;
    int temperature_c = 0;
    int humidity = 0;
    int wind_kmh = 0;
    bool valid = false;
};

class WeatherService {
public:
    static WeatherService& GetInstance() {
        static WeatherService instance;
        return instance;
    }

    WeatherService(const WeatherService&) = delete;
    WeatherService& operator=(const WeatherService&) = delete;

    bool NeedsUpdate() const {
        if (!WifiManager::GetInstance().IsConnected()) {
            return false;
        }
        if (fetching_.load()) {
            return false;
        }
        const int64_t now = esp_timer_get_time();
        if (last_attempt_us_ == 0) {
            return true;
        }
        if (!has_success_) {
            // Retry failed fetches every 60 seconds
            return (now - last_attempt_us_) >= 60LL * 1000000LL;
        }
        return (now - last_attempt_us_) >= kUpdateIntervalUs;
    }

    void SetCity(const std::string& city) {
        if (city.empty()) return;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            city_override_ = city;
            last_attempt_us_ = 0;
        }
        Settings settings("wifi", true);
        settings.SetString("weather_city", city);
    }

    void ForceRefresh() {
        std::lock_guard<std::mutex> lock(mutex_);
        last_attempt_us_ = 0;
    }

    WeatherData GetWeatherData() const {
        std::lock_guard<std::mutex> lock(mutex_);
        return data_;
    }

    bool FetchWeatherData() {
        if (!WifiManager::GetInstance().IsConnected()) {
            return false;
        }
        bool expected = false;
        if (!fetching_.compare_exchange_strong(expected, true)) {
            return false;
        }
        struct FetchGuard {
            std::atomic<bool>& flag;
            ~FetchGuard() { flag.store(false); }
        } guard{fetching_};

        last_attempt_us_ = esp_timer_get_time();

        std::string city;
        std::string api_key;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            city = city_override_;
        }
        {
            Settings settings("wifi", false);
            if (city.empty()) {
                city = settings.GetString("weather_city", "");
            }
            api_key = settings.GetString("weather_api_key", "");
        }
        if (city.empty() || city == "auto") {
            city = kDefaultCity;
        }
        if (api_key.empty()) {
            api_key = kDefaultApiKey;
        }

        const std::string url =
            "https://api.openweathermap.org/data/2.5/weather?q=" + UrlEncode(city) +
            "&appid=" + UrlEncode(api_key) + "&units=metric&lang=vi";

        auto network = Board::GetInstance().GetNetwork();
        if (network == nullptr) {
            return false;
        }
        auto http = network->CreateHttp(0);
        if (!http) {
            return false;
        }
        http->SetTimeout(10000);
        http->SetHeader("User-Agent", "Movecall-Moji-Weather/1.0");
        http->SetHeader("Accept", "application/json");

        auto open_res = http->Open("GET", url);
        if (!open_res) {
            ESP_LOGW(kTag, "Failed to open weather HTTP connection");
            return false;
        }
        auto status_res = http->GetStatusCode();
        if (!status_res || *status_res != 200) {
            ESP_LOGW(kTag, "Weather HTTP status: %d", status_res ? *status_res : -1);
            http->Close();
            return false;
        }
        const std::string body = http->ReadAll();
        http->Close();
        if (body.empty()) {
            return false;
        }

        cJSON* root = cJSON_Parse(body.c_str());
        if (root == nullptr) {
            ESP_LOGW(kTag, "Failed to parse weather JSON");
            return false;
        }

        WeatherData parsed;
        parsed.city = city;
        cJSON* name_obj = cJSON_GetObjectItem(root, "name");
        if (cJSON_IsString(name_obj) && name_obj->valuestring && name_obj->valuestring[0] != '\0') {
            parsed.city = name_obj->valuestring;
        }
        cJSON* main_obj = cJSON_GetObjectItem(root, "main");
        if (main_obj != nullptr) {
            cJSON* t = cJSON_GetObjectItem(main_obj, "temp");
            cJSON* h = cJSON_GetObjectItem(main_obj, "humidity");
            if (cJSON_IsNumber(t)) parsed.temperature_c = static_cast<int>(std::lround(t->valuedouble));
            if (cJSON_IsNumber(h)) parsed.humidity = h->valueint;
        }
        cJSON* wind_obj = cJSON_GetObjectItem(root, "wind");
        if (wind_obj != nullptr) {
            cJSON* s = cJSON_GetObjectItem(wind_obj, "speed");
            if (cJSON_IsNumber(s)) {
                parsed.wind_kmh = static_cast<int>(std::lround(s->valuedouble * 3.6));
            }
        }
        cJSON* w_arr = cJSON_GetObjectItem(root, "weather");
        if (cJSON_IsArray(w_arr) && cJSON_GetArraySize(w_arr) > 0) {
            cJSON* w0 = cJSON_GetArrayItem(w_arr, 0);
            cJSON* desc = cJSON_GetObjectItem(w0, "description");
            if (cJSON_IsString(desc) && desc->valuestring) {
                parsed.condition = CapitalizeAscii(desc->valuestring);
            }
        }
        if (parsed.condition.empty()) {
            parsed.condition = "Ổn định";
        }
        cJSON* dt_obj = cJSON_GetObjectItem(root, "dt");
        if (cJSON_IsNumber(dt_obj) && dt_obj->valuedouble > 1700000000.0 &&
            std::time(nullptr) < 1700000000) {
            struct timeval tv{};
            tv.tv_sec = static_cast<time_t>(dt_obj->valuedouble);
            tv.tv_usec = 0;
            settimeofday(&tv, nullptr);
            ESP_LOGI(kTag, "System UTC clock synced from OpenWeatherMap dt=%ld",
                     static_cast<long>(tv.tv_sec));
        }
        parsed.valid = true;
        cJSON_Delete(root);

        {
            std::lock_guard<std::mutex> lock(mutex_);
            data_ = parsed;
            has_success_ = true;
        }
        ESP_LOGI(kTag, "Weather updated: %s, %d C, %d%%, %d km/h (%s)",
                 parsed.city.c_str(), parsed.temperature_c, parsed.humidity,
                 parsed.wind_kmh, parsed.condition.c_str());
        return true;
    }

private:
    WeatherService() = default;
    ~WeatherService() = default;

    static std::string UrlEncode(const std::string& value) {
        std::string out;
        out.reserve(value.size() * 3);
        char hex[4];
        for (unsigned char c : value) {
            if (std::isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~') {
                out.push_back(static_cast<char>(c));
            } else if (c == ' ') {
                out.append("%20");
            } else {
                std::snprintf(hex, sizeof(hex), "%%%02X", c);
                out.append(hex);
            }
        }
        return out;
    }

    static std::string CapitalizeAscii(std::string s) {
        if (!s.empty()) {
            const unsigned char c = static_cast<unsigned char>(s[0]);
            if (c >= 'a' && c <= 'z') {
                s[0] = static_cast<char>(std::toupper(c));
            }
        }
        return s;
    }

    mutable std::mutex mutex_;
    WeatherData data_{};
    std::string city_override_;
    int64_t last_attempt_us_ = 0;
    bool has_success_ = false;
    std::atomic<bool> fetching_{false};
};

}  // namespace moji_weather
