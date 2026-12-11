#pragma once

#include "application.h"
#include "audio/audio_codec.h"
#include "board.h"
#include "display/display.h"
#include "settings.h"
#include "system_info.h"

#include <cJSON.h>
#include <esp_ae_rate_cvt.h>
#include <esp_audio_dec_default.h>
#include <esp_audio_simple_dec.h>
#include <esp_audio_simple_dec_default.h>
#include <esp_heap_caps.h>
#include <esp_log.h>
#include <esp_pthread.h>
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <psa/crypto.h>

#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <map>
#include <mutex>
#include <queue>
#include <string>
#include <thread>
#include <vector>

namespace moji_media {

inline constexpr const char* kTag = "MojiMedia";
inline constexpr const char* kDefaultMusicUrl = "http://www.xiaozhishop.xyz:5005";
inline constexpr const char* kMusicSecretKey = "your-esp32-secret-key-2024";
inline constexpr size_t kMaxBufferBytes = 256 * 1024;
inline constexpr size_t kMinBufferBytes = 24 * 1024;

struct RadioStation {
    std::string name;
    std::string url;
    float gain = 1.0f;
};

struct MediaChunk {
    uint8_t* data = nullptr;
    size_t size = 0;
};

class MojiMediaPlayer {
public:
    static MojiMediaPlayer& GetInstance() {
        static MojiMediaPlayer instance;
        return instance;
    }

    MojiMediaPlayer(const MojiMediaPlayer&) = delete;
    MojiMediaPlayer& operator=(const MojiMediaPlayer&) = delete;

    void Initialize() {
        std::call_once(dec_reg_flag_, []() {
            esp_audio_dec_register_default();
            esp_audio_simple_dec_register_default();
        });
        if (stations_.empty()) {
            InitStations();
        }
    }

    bool IsPlaying() const { return active_.load(); }

    void OnDeviceStateChanged(DeviceState state) {
        if (state != kDeviceStateIdle && active_.load() && !waiting_idle_.load()) {
            ESP_LOGI(kTag, "Device state changed (%d); stopping media playback", static_cast<int>(state));
            Stop();
        }
    }

    std::vector<std::string> GetStationList() const {
        std::vector<std::string> list;
        list.reserve(stations_.size());
        for (const auto& kv : stations_) {
            list.push_back(kv.first + " - " + kv.second.name);
        }
        return list;
    }

    bool PlaySong(const std::string& song_name, const std::string& artist_name = "") {
        Initialize();
        Stop();

        const std::string base_url = GetMusicBaseUrl();
        const std::string query_url = base_url + "/stream_pcm?song=" + UrlEncode(song_name) +
                                      "&artist=" + UrlEncode(artist_name);
        ESP_LOGI(kTag, "Music query: %s", query_url.c_str());

        auto network = Board::GetInstance().GetNetwork();
        if (network == nullptr) return false;
        auto http = network->CreateHttp(0);
        if (!http) return false;
        http->SetTimeout(10000);
        http->SetHeader("User-Agent", "ESP32-Music-Player/1.0");
        http->SetHeader("Accept", "application/json");
        AddMusicAuthHeaders(http.get());

        if (!http->Open("GET", query_url)) {
            ESP_LOGE(kTag, "Failed to connect music server");
            return false;
        }
        auto status = http->GetStatusCode();
        if (!status || *status != 200) {
            ESP_LOGE(kTag, "Music server status: %d", status ? *status : -1);
            http->Close();
            return false;
        }
        const std::string resp = http->ReadAll();
        http->Close();
        if (resp.empty()) return false;

        cJSON* json = cJSON_Parse(resp.c_str());
        if (json == nullptr) return false;

        std::string title = song_name;
        std::string artist = artist_name;
        std::string audio_path;
        cJSON* j_title = cJSON_GetObjectItem(json, "title");
        cJSON* j_artist = cJSON_GetObjectItem(json, "artist");
        cJSON* j_audio = cJSON_GetObjectItem(json, "audio_url");
        if (cJSON_IsString(j_title) && j_title->valuestring && j_title->valuestring[0] != '\0') {
            title = j_title->valuestring;
        }
        if (cJSON_IsString(j_artist) && j_artist->valuestring && j_artist->valuestring[0] != '\0') {
            artist = j_artist->valuestring;
        }
        if (cJSON_IsString(j_audio) && j_audio->valuestring) {
            audio_path = j_audio->valuestring;
        }
        cJSON_Delete(json);

        if (audio_path.empty()) {
            ESP_LOGW(kTag, "Music response missing audio_url");
            return false;
        }

        std::string stream_url = audio_path;
        if (audio_path.rfind("http", 0) != 0) {
            stream_url = BuildUrlWithParams(base_url, audio_path);
        }

        const std::string banner =
            artist.empty() ? ("Nhạc: " + title) : ("Nhạc: " + title + " · " + artist);
        return StartStream(stream_url, ESP_AUDIO_SIMPLE_DEC_TYPE_MP3, 1.0f, banner, true);
    }

    bool PlayRadio(const std::string& station_or_url) {
        Initialize();
        if (station_or_url.empty()) return false;

        if (station_or_url.rfind("http://", 0) == 0 || station_or_url.rfind("https://", 0) == 0) {
            return StartStream(station_or_url, ESP_AUDIO_SIMPLE_DEC_TYPE_AAC, 4.0f,
                               "Radio: Custom Stream", false);
        }

        const RadioStation* found = FindStation(station_or_url);
        if (found == nullptr) {
            ESP_LOGW(kTag, "Radio station not found: %s", station_or_url.c_str());
            return false;
        }
        return StartStream(found->url, ESP_AUDIO_SIMPLE_DEC_TYPE_AAC, found->gain,
                           "Radio: " + found->name, false);
    }

    void Stop() {
        if (!active_.load() && !downloading_.load() && !download_thread_.joinable() &&
            !play_thread_.joinable()) {
            return;
        }
        active_.store(false);
        downloading_.store(false);
        waiting_idle_.store(false);
        {
            std::lock_guard<std::mutex> lock(buf_mutex_);
            buf_cv_.notify_all();
        }
        if (download_thread_.joinable()) {
            download_thread_.join();
        }
        if (play_thread_.joinable()) {
            play_thread_.join();
        }
        ClearBuffer();
        UpdateBanner("");
    }

private:
    MojiMediaPlayer() = default;
    ~MojiMediaPlayer() { Stop(); }

    void InitStations() {
        stations_["VOV1"] = {"VOV 1 - Thời sự", "https://stream.vovmedia.vn/vov-1", 4.5f};
        stations_["VOV2"] = {"VOV 2 - Văn hóa & Giáo dục", "https://stream.vovmedia.vn/vov-2", 4.0f};
        stations_["VOV3"] = {"VOV 3 - Âm nhạc & Giải trí", "https://stream.vovmedia.vn/vov-3", 4.4f};
        stations_["VOV5"] = {"VOV 5 - Đối ngoại", "https://stream.vovmedia.vn/vov5", 4.1f};
        stations_["VOV_GT_HN"] = {"VOV Giao thông Hà Nội", "https://stream.vovmedia.vn/vovgt-hn", 4.7f};
        stations_["VOV_GT_HCM"] = {"VOV Giao thông TP.HCM", "https://stream.vovmedia.vn/vovgt-hcm", 4.7f};
        stations_["VOV_MEKONG"] = {"VOV Mekong FM", "https://stream.vovmedia.vn/vovmekong", 4.6f};
        stations_["VOV4_MIENTRUNG"] = {"VOV4 Miền Trung", "https://stream.vovmedia.vn/vov4mt", 4.3f};
        stations_["VOV4_TAYBAC"] = {"VOV4 Tây Bắc", "https://stream.vovmedia.vn/vov4tb", 4.4f};
        stations_["VOV4_DONGBAC"] = {"VOV4 Đông Bắc", "https://stream.vovmedia.vn/vov4db", 4.4f};
        stations_["VOV4_TAYNGUYEN"] = {"VOV4 Tây Nguyên", "https://stream.vovmedia.vn/vov4tn", 4.5f};
        stations_["VOV4_DBSCL"] = {"VOV4 ĐBSCL", "https://stream.vovmedia.vn/vov4dbscl", 4.5f};
        stations_["VOV4_HCM"] = {"VOV4 TP.HCM", "https://stream.vovmedia.vn/vov4hcm", 4.5f};
        stations_["VOV5_ENGLISH"] = {"VOV 5 - English 24/7", "https://stream.vovmedia.vn/vov247", 4.0f};
    }

    static std::string ToLowerAscii(std::string s) {
        for (char& ch : s) {
            const unsigned char c = static_cast<unsigned char>(ch);
            if (c >= 'A' && c <= 'Z') ch = static_cast<char>(c - 'A' + 'a');
        }
        return s;
    }

    const RadioStation* FindStation(const std::string& input) const {
        const std::string q = ToLowerAscii(input);
        auto it = stations_.find(input);
        if (it != stations_.end()) return &it->second;
        for (const auto& kv : stations_) {
            if (ToLowerAscii(kv.first) == q) return &kv.second;
        }
        for (const auto& kv : stations_) {
            const std::string name_l = ToLowerAscii(kv.second.name);
            if (name_l.find(q) != std::string::npos || q.find(name_l) != std::string::npos) {
                return &kv.second;
            }
        }
        if (q.find("vov1") != std::string::npos || q.find("vov 1") != std::string::npos ||
            q.find("một") != std::string::npos) {
            auto v1 = stations_.find("VOV1");
            if (v1 != stations_.end()) return &v1->second;
        }
        if (q.find("vov2") != std::string::npos || q.find("vov 2") != std::string::npos) {
            auto v2 = stations_.find("VOV2");
            if (v2 != stations_.end()) return &v2->second;
        }
        if (q.find("vov3") != std::string::npos || q.find("vov 3") != std::string::npos) {
            auto v3 = stations_.find("VOV3");
            if (v3 != stations_.end()) return &v3->second;
        }
        if (q.find("giao thông") != std::string::npos || q.find("giao thong") != std::string::npos) {
            const char* key = (q.find("hà nội") != std::string::npos || q.find("ha noi") != std::string::npos)
                                  ? "VOV_GT_HN"
                                  : "VOV_GT_HCM";
            auto gt = stations_.find(key);
            if (gt != stations_.end()) return &gt->second;
        }
        return nullptr;
    }

    static std::string GetMusicBaseUrl() {
        Settings settings("wifi", false);
        std::string url = settings.GetString("music_url", "");
        if (url.empty()) url = kDefaultMusicUrl;
        return url;
    }

    static std::string UrlEncode(const std::string& str) {
        std::string out;
        out.reserve(str.size() * 3);
        char hex[4];
        for (unsigned char c : str) {
            if (std::isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~') {
                out.push_back(static_cast<char>(c));
            } else if (c == ' ') {
                out.push_back('+');
            } else {
                std::snprintf(hex, sizeof(hex), "%%%02X", c);
                out.append(hex);
            }
        }
        return out;
    }

    static std::string BuildUrlWithParams(const std::string& base_url, const std::string& path_and_query) {
        const size_t qpos = path_and_query.find('?');
        if (qpos == std::string::npos) {
            return base_url + path_and_query;
        }
        std::string result = base_url + path_and_query.substr(0, qpos) + "?";
        const std::string query = path_and_query.substr(qpos + 1);
        size_t pos = 0;
        while (pos < query.size()) {
            const size_t amp = query.find('&', pos);
            const std::string param =
                (amp == std::string::npos) ? query.substr(pos) : query.substr(pos, amp - pos);
            const size_t eq = param.find('=');
            if (eq != std::string::npos) {
                result += param.substr(0, eq) + "=" + UrlEncode(param.substr(eq + 1));
            } else {
                result += param;
            }
            if (amp == std::string::npos) break;
            result += "&";
            pos = amp + 1;
        }
        return result;
    }

    static void AddMusicAuthHeaders(Http* http) {
        if (http == nullptr) return;
        const int64_t timestamp = esp_timer_get_time() / 1000000;
        const std::string mac = SystemInfo::GetMacAddress();
        std::string chip_id = mac;
        chip_id.erase(std::remove(chip_id.begin(), chip_id.end(), ':'), chip_id.end());
        const std::string data =
            mac + ":" + chip_id + ":" + std::to_string(timestamp) + ":" + kMusicSecretKey;
        unsigned char hash[32]{};
        size_t hash_len = 0;
        if (psa_crypto_init() == PSA_SUCCESS) {
            psa_hash_compute(PSA_ALG_SHA_256,
                             reinterpret_cast<const uint8_t*>(data.data()), data.size(),
                             hash, sizeof(hash), &hash_len);
        }
        std::string key;
        key.reserve(32);
        char hex[3];
        for (int i = 0; i < 16; ++i) {
            std::snprintf(hex, sizeof(hex), "%02X", hash[i]);
            key += hex;
        }
        http->SetHeader("X-MAC-Address", mac);
        http->SetHeader("X-Chip-ID", chip_id);
        http->SetHeader("X-Timestamp", std::to_string(timestamp));
        http->SetHeader("X-Dynamic-Key", key);
    }

    static void UpdateBanner(const std::string& text) {
        Application::GetInstance().Schedule([text]() {
            auto display = Board::GetInstance().GetDisplay();
            if (display != nullptr) {
                display->SetChatMessage("assistant", text.c_str());
            }
        });
    }

    bool StartStream(const std::string& url, esp_audio_simple_dec_type_t dec_type,
                     float gain, const std::string& banner, bool with_music_auth) {
        Stop();
        ClearBuffer();

        active_.store(true);
        downloading_.store(true);
        waiting_idle_.store(true);
        banner_ = banner;

        esp_pthread_cfg_t dl_cfg = esp_pthread_get_default_config();
        dl_cfg.stack_size = 5120;
        dl_cfg.prio = 4;
        dl_cfg.thread_name = "moji_media_dl";
        esp_pthread_set_cfg(&dl_cfg);
        download_thread_ = std::thread(&MojiMediaPlayer::DownloadTask, this, url, with_music_auth);

        esp_pthread_cfg_t play_cfg = esp_pthread_get_default_config();
        play_cfg.stack_size = 8192;
        play_cfg.prio = 5;
        play_cfg.thread_name = "moji_media_play";
        esp_pthread_set_cfg(&play_cfg);
        play_thread_ = std::thread(&MojiMediaPlayer::PlayTask, this, dec_type, gain);
        return true;
    }

    void ClearBuffer() {
        std::lock_guard<std::mutex> lock(buf_mutex_);
        while (!chunks_.empty()) {
            auto c = chunks_.front();
            chunks_.pop();
            if (c.data != nullptr) heap_caps_free(c.data);
        }
        buffered_bytes_ = 0;
    }

    void DownloadTask(std::string url, bool with_music_auth) {
        auto network = Board::GetInstance().GetNetwork();
        if (network == nullptr) {
            downloading_.store(false);
            buf_cv_.notify_all();
            return;
        }
        auto http = network->CreateHttp(0);
        if (!http) {
            downloading_.store(false);
            buf_cv_.notify_all();
            return;
        }
        http->SetTimeout(15000);
        http->SetKeepAlive(true);
        http->SetHeader("User-Agent", "ESP32-Music-Player/1.0");
        http->SetHeader("Accept", "*/*");
        if (with_music_auth) {
            AddMusicAuthHeaders(http.get());
        }

        if (!http->Open("GET", url)) {
            ESP_LOGE(kTag, "Stream open failed: %s", url.c_str());
            downloading_.store(false);
            active_.store(false);
            buf_cv_.notify_all();
            return;
        }
        auto status = http->GetStatusCode();
        if (!status || (*status != 200 && *status != 206)) {
            ESP_LOGE(kTag, "Stream HTTP status %d", status ? *status : -1);
            http->Close();
            downloading_.store(false);
            active_.store(false);
            buf_cv_.notify_all();
            return;
        }

        constexpr size_t kReadSize = 4096;
        std::vector<char> tmp(kReadSize);
        while (downloading_.load() && active_.load()) {
            {
                std::unique_lock<std::mutex> lock(buf_mutex_);
                buf_cv_.wait(lock, [this]() {
                    return !downloading_.load() || !active_.load() || buffered_bytes_ < kMaxBufferBytes;
                });
                if (!downloading_.load() || !active_.load()) break;
            }

            auto read_res = http->Read(tmp.data(), tmp.size());
            if (!read_res) {
                ESP_LOGW(kTag, "Stream read error");
                break;
            }
            const int n = *read_res;
            if (n <= 0) {
                break;
            }
            uint8_t* mem = static_cast<uint8_t*>(
                heap_caps_malloc(static_cast<size_t>(n), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
            if (mem == nullptr) {
                mem = static_cast<uint8_t*>(heap_caps_malloc(static_cast<size_t>(n), MALLOC_CAP_8BIT));
            }
            if (mem == nullptr) {
                break;
            }
            std::memcpy(mem, tmp.data(), static_cast<size_t>(n));
            {
                std::lock_guard<std::mutex> lock(buf_mutex_);
                chunks_.push(MediaChunk{mem, static_cast<size_t>(n)});
                buffered_bytes_ += static_cast<size_t>(n);
            }
            buf_cv_.notify_all();
        }
        http->Close();
        downloading_.store(false);
        buf_cv_.notify_all();
    }

    void PlayTask(esp_audio_simple_dec_type_t dec_type, float gain) {
        // Wait until TTS finishes and XiaoZhi returns to Idle before playing audio.
        auto& app = Application::GetInstance();
        while (active_.load()) {
            if (app.GetDeviceState() == kDeviceStateIdle && app.GetAudioService().IsPlaybackIdle()) {
                break;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
        }
        waiting_idle_.store(false);
        if (!active_.load()) return;

        // Wait for initial pre-buffer
        {
            std::unique_lock<std::mutex> lock(buf_mutex_);
            buf_cv_.wait(lock, [this]() {
                return !active_.load() || !downloading_.load() || buffered_bytes_ >= kMinBufferBytes;
            });
        }
        if (!active_.load()) return;

        esp_audio_simple_dec_cfg_t dec_cfg{};
        dec_cfg.dec_type = dec_type;
        esp_audio_simple_dec_handle_t decoder = nullptr;
        if (esp_audio_simple_dec_open(&dec_cfg, &decoder) != ESP_AUDIO_ERR_OK || decoder == nullptr) {
            ESP_LOGE(kTag, "Failed to open audio decoder type=%d", static_cast<int>(dec_type));
            active_.store(false);
            downloading_.store(false);
            buf_cv_.notify_all();
            return;
        }

        UpdateBanner(banner_);

        auto codec = Board::GetInstance().GetAudioCodec();
        const int target_rate = (codec != nullptr && codec->output_sample_rate() > 0)
                                    ? codec->output_sample_rate()
                                    : 24000;

        esp_ae_rate_cvt_handle_t resampler = nullptr;
        uint32_t resampler_src_rate = 0;
        bool info_ready = false;
        esp_audio_simple_dec_info_t dec_info{};

        std::vector<uint8_t> in_buf;
        in_buf.reserve(16384);
        std::vector<uint8_t> out_buf(8192);
        std::vector<int16_t> mono_pcm;
        std::vector<int16_t> resampled_pcm;

        while (active_.load()) {
            if (app.GetDeviceState() != kDeviceStateIdle) {
                break;
            }

            if (in_buf.size() < 4096) {
                MediaChunk chunk;
                bool got = false;
                bool eos = false;
                {
                    std::unique_lock<std::mutex> lock(buf_mutex_);
                    buf_cv_.wait(lock, [this]() {
                        return !active_.load() || !chunks_.empty() || !downloading_.load();
                    });
                    if (!active_.load()) break;
                    if (!chunks_.empty()) {
                        chunk = chunks_.front();
                        chunks_.pop();
                        buffered_bytes_ -= chunk.size;
                        got = true;
                    } else if (!downloading_.load()) {
                        eos = true;
                    }
                }
                if (got && chunk.data != nullptr) {
                    in_buf.insert(in_buf.end(), chunk.data, chunk.data + chunk.size);
                    heap_caps_free(chunk.data);
                    buf_cv_.notify_all();
                } else if (eos && in_buf.empty()) {
                    break;
                }
            }

            if (in_buf.empty()) continue;

            const bool eos_now = (!downloading_.load() && chunks_.empty());
            esp_audio_simple_dec_raw_t raw{};
            raw.buffer = in_buf.data();
            raw.len = static_cast<uint32_t>(in_buf.size());
            raw.eos = eos_now;

            esp_audio_simple_dec_out_t out_frame{};
            out_frame.buffer = out_buf.data();
            out_frame.len = static_cast<uint32_t>(out_buf.size());

            while (raw.len > 0 && active_.load()) {
                if (app.GetDeviceState() != kDeviceStateIdle) {
                    active_.store(false);
                    break;
                }
                const esp_audio_err_t ret = esp_audio_simple_dec_process(decoder, &raw, &out_frame);
                if (ret == ESP_AUDIO_ERR_BUFF_NOT_ENOUGH) {
                    out_buf.resize(out_frame.needed_size);
                    out_frame.buffer = out_buf.data();
                    out_frame.len = out_frame.needed_size;
                    continue;
                }
                if (ret != ESP_AUDIO_ERR_OK) {
                    ESP_LOGW(kTag, "Audio decode error: %d", ret);
                    in_buf.clear();
                    break;
                }
                if (out_frame.decoded_size > 0) {
                    if (!info_ready) {
                        if (esp_audio_simple_dec_get_info(decoder, &dec_info) == ESP_AUDIO_ERR_OK) {
                            info_ready = true;
                            ESP_LOGI(kTag, "Stream decoded: %lu Hz, %u ch, %u bit",
                                     static_cast<unsigned long>(dec_info.sample_rate),
                                     dec_info.channel, dec_info.bits_per_sample);
                        }
                    }

                    const int channels = (dec_info.channel > 0) ? dec_info.channel : 2;
                    const int src_rate = (dec_info.sample_rate > 0)
                                             ? static_cast<int>(dec_info.sample_rate)
                                             : target_rate;
                    const int total_samples = static_cast<int>(out_frame.decoded_size / sizeof(int16_t));
                    const int mono_samples = total_samples / channels;
                    const int16_t* pcm_in = reinterpret_cast<const int16_t*>(out_frame.buffer);

                    mono_pcm.resize(static_cast<size_t>(mono_samples));
                    for (int i = 0; i < mono_samples; ++i) {
                        int32_t s = 0;
                        if (channels == 2) {
                            s = (static_cast<int32_t>(pcm_in[i * 2]) + pcm_in[i * 2 + 1]) / 2;
                        } else {
                            s = pcm_in[i];
                        }
                        s = static_cast<int32_t>(s * gain);
                        if (s > INT16_MAX) s = INT16_MAX;
                        if (s < INT16_MIN) s = INT16_MIN;
                        mono_pcm[static_cast<size_t>(i)] = static_cast<int16_t>(s);
                    }

                    if (src_rate != target_rate) {
                        if (resampler == nullptr || resampler_src_rate != static_cast<uint32_t>(src_rate)) {
                            if (resampler != nullptr) {
                                esp_ae_rate_cvt_close(resampler);
                                resampler = nullptr;
                            }
                            esp_ae_rate_cvt_cfg_t cfg{};
                            cfg.src_rate = static_cast<uint32_t>(src_rate);
                            cfg.dest_rate = static_cast<uint32_t>(target_rate);
                            cfg.channel = 1;
                            cfg.bits_per_sample = 16;
                            cfg.complexity = 2;
                            cfg.perf_type = ESP_AE_RATE_CVT_PERF_TYPE_MEMORY;
                            if (esp_ae_rate_cvt_open(&cfg, &resampler) == ESP_AE_ERR_OK) {
                                resampler_src_rate = static_cast<uint32_t>(src_rate);
                            }
                        }
                        if (resampler != nullptr && !mono_pcm.empty()) {
                            uint32_t max_out = 0;
                            esp_ae_rate_cvt_get_max_out_sample_num(
                                resampler, static_cast<uint32_t>(mono_pcm.size()), &max_out);
                            resampled_pcm.resize(max_out);
                            uint32_t actual_out = max_out;
                            if (esp_ae_rate_cvt_process(
                                    resampler,
                                    reinterpret_cast<esp_ae_sample_t>(mono_pcm.data()),
                                    static_cast<uint32_t>(mono_pcm.size()),
                                    reinterpret_cast<esp_ae_sample_t>(resampled_pcm.data()),
                                    &actual_out) == ESP_AE_ERR_OK) {
                                resampled_pcm.resize(actual_out);
                                if (codec != nullptr && !resampled_pcm.empty()) {
                                    if (!codec->output_enabled()) codec->EnableOutput(true);
                                    codec->OutputData(resampled_pcm);
                                }
                            }
                        }
                    } else if (codec != nullptr && !mono_pcm.empty()) {
                        if (!codec->output_enabled()) codec->EnableOutput(true);
                        codec->OutputData(mono_pcm);
                    }
                }

                if (raw.consumed == 0) break;
                raw.buffer += raw.consumed;
                raw.len -= raw.consumed;
            }

            if (raw.len < in_buf.size()) {
                const size_t consumed_total = in_buf.size() - raw.len;
                in_buf.erase(in_buf.begin(), in_buf.begin() + static_cast<ptrdiff_t>(consumed_total));
            }
            if (eos_now && in_buf.empty()) {
                break;
            }
        }

        if (resampler != nullptr) {
            esp_ae_rate_cvt_close(resampler);
        }
        esp_audio_simple_dec_close(decoder);
        active_.store(false);
        downloading_.store(false);
        UpdateBanner("");
    }

    std::once_flag dec_reg_flag_;
    std::map<std::string, RadioStation> stations_;
    std::atomic<bool> active_{false};
    std::atomic<bool> downloading_{false};
    std::atomic<bool> waiting_idle_{false};
    std::string banner_;
    std::thread download_thread_;
    std::thread play_thread_;
    std::mutex buf_mutex_;
    std::condition_variable buf_cv_;
    std::queue<MediaChunk> chunks_;
    size_t buffered_bytes_ = 0;
};

}  // namespace moji_media
