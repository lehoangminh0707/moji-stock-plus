#include "moji_wireguard.h"

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <string>
#include <vector>

#include "esp_http_client.h"
#include "esp_log.h"
#include "esp_mac.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

namespace moji_wireguard {
namespace {
constexpr char TAG[] = "MojiWgProvision";
constexpr char kBaseUrl[] = "http://192.168.1.100:8080/wg";
constexpr int64_t kPollIntervalUs = 60LL * 1000LL * 1000LL;
constexpr size_t kMaxConfigBytes = 16 * 1024;
std::mutex g_provision_mutex;
bool g_task_running = false;
int64_t g_last_poll_us = 0;
std::string g_last_applied_body;

struct HttpBody {
    std::string data;
    bool too_large = false;
};

esp_err_t HttpEvent(esp_http_client_event_t* event) {
    if (event == nullptr || event->user_data == nullptr) return ESP_OK;
    auto* body = static_cast<HttpBody*>(event->user_data);
    if (event->event_id == HTTP_EVENT_ON_DATA && event->data && event->data_len > 0) {
        const size_t count = static_cast<size_t>(event->data_len);
        if (body->data.size() + count > kMaxConfigBytes) {
            body->too_large = true;
            return ESP_FAIL;
        }
        body->data.append(static_cast<const char*>(event->data), count);
    }
    return ESP_OK;
}

std::string UrlEncodePathSegment(const std::string& value) {
    static constexpr char hex[] = "0123456789ABCDEF";
    std::string out;
    for (unsigned char ch : value) {
        if ((ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') ||
            (ch >= '0' && ch <= '9') || ch == '-' || ch == '_' || ch == '.') {
            out.push_back(static_cast<char>(ch));
        } else {
            out.push_back('%');
            out.push_back(hex[ch >> 4]);
            out.push_back(hex[ch & 0x0F]);
        }
    }
    return out;
}

bool GetDeviceIdentity(std::string* device_id, std::string* ssid) {
    if (device_id == nullptr || ssid == nullptr) return false;
    uint8_t mac[6]{};
    if (esp_read_mac(mac, ESP_MAC_WIFI_STA) != ESP_OK) return false;
    char mac_text[13]{};
    std::snprintf(mac_text, sizeof(mac_text), "%02X%02X%02X%02X%02X%02X",
                  mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);

    wifi_config_t wifi_config{};
    if (esp_wifi_get_config(WIFI_IF_STA, &wifi_config) != ESP_OK) return false;
    const size_t ssid_len = strnlen(reinterpret_cast<const char*>(wifi_config.sta.ssid),
                                    sizeof(wifi_config.sta.ssid));
    if (ssid_len == 0) return false;
    *device_id = mac_text;
    ssid->assign(reinterpret_cast<const char*>(wifi_config.sta.ssid), ssid_len);
    return true;
}

bool ParseIPv4Cidr(const std::string& value, std::string* address, std::string* netmask) {
    const size_t slash = value.find('/');
    if (slash == std::string::npos || slash == 0 || slash + 1 >= value.size()) return false;
    char* end = nullptr;
    const long prefix = std::strtol(value.c_str() + slash + 1, &end, 10);
    if (end == value.c_str() + slash + 1 || *end != '\0' || prefix < 1 || prefix > 32) return false;
    const std::string ip = value.substr(0, slash);
    unsigned a=0,b=0,c=0,d=0;
    char tail=0;
    if (std::sscanf(ip.c_str(), "%u.%u.%u.%u%c", &a,&b,&c,&d,&tail) != 4 ||
        a > 255 || b > 255 || c > 255 || d > 255) return false;
    const uint32_t mask = prefix == 32 ? 0xFFFFFFFFu : (0xFFFFFFFFu << (32 - prefix));
    char mask_text[16]{};
    std::snprintf(mask_text, sizeof(mask_text), "%u.%u.%u.%u",
                  (mask >> 24) & 255, (mask >> 16) & 255, (mask >> 8) & 255, mask & 255);
    *address = ip;
    *netmask = mask_text;
    return true;
}

struct ParsedConfig {
    std::string address;
    std::string interface_netmask;
    std::string private_key;
    std::string peer_public_key;
    std::string preshared_key;
    std::string endpoint;
    uint16_t port = 51820;
    std::string allowed_ip;
    std::string allowed_netmask;
    uint16_t keepalive = 25;
    bool has_interface = false;
    bool has_peer = false;
};

bool ParseConfig(const std::string& body, ParsedConfig* parsed, std::string* error) {
    if (parsed == nullptr || body.empty() || body.size() > kMaxConfigBytes) {
        if (error) *error = "Empty or oversized WireGuard configuration.";
        return false;
    }
    enum class Section { None, Interface, Peer };
    Section section = Section::None;
    bool seen_address=false, seen_private=false, seen_public=false, seen_endpoint=false, seen_allowed=false;
    unsigned peer_count=0;
    size_t pos=0;
    while (pos <= body.size()) {
        const size_t end=body.find('\n',pos);
        std::string line=body.substr(pos,end==std::string::npos?std::string::npos:end-pos);
        pos=end==std::string::npos?body.size()+1:end+1;
        if (!line.empty() && line.back()=='\r') line.pop_back();
        const size_t comment=line.find_first_of("#;");
        if (comment!=std::string::npos) line.resize(comment);
        auto trim=[](std::string& s) {
            const size_t first=s.find_first_not_of(" \t");
            if(first==std::string::npos){s.clear();return;}
            const size_t last=s.find_last_not_of(" \t");
            s=s.substr(first,last-first+1);
        };
        trim(line);
        if(line.empty()) continue;
        if(line=="[Interface]") {
            if(parsed->has_interface) { if(error)*error="Multiple [Interface] sections are not supported."; return false; }
            parsed->has_interface=true; section=Section::Interface; continue;
        }
        if(line=="[Peer]") {
            ++peer_count;
            if(peer_count>1) { if(error)*error="Only one [Peer] is supported by this firmware."; return false; }
            parsed->has_peer=true; section=Section::Peer; continue;
        }
        const size_t eq=line.find('=');
        if(eq==std::string::npos || section==Section::None) { if(error)*error="Invalid WireGuard .conf syntax."; return false; }
        std::string key=line.substr(0,eq), value=line.substr(eq+1);
        trim(key); trim(value);
        if(key.empty() || value.empty()) { if(error)*error="Empty WireGuard directive."; return false; }
        if(section==Section::Interface) {
            if(key=="PrivateKey") { if(seen_private){if(error)*error="Duplicate PrivateKey.";return false;} parsed->private_key=value;seen_private=true; }
            else if(key=="Address") {
                if(seen_address){if(error)*error="Multiple Address entries are not supported.";return false;}
                if(value.find(',')!=std::string::npos || !ParseIPv4Cidr(value,&parsed->address,&parsed->interface_netmask)) { if(error)*error="Address must contain one IPv4 CIDR.";return false; }
                seen_address=true;
            } else if(key=="DNS") {
                // DNS is intentionally ignored: the current ESP32 client does not alter system DNS.
            } else {
                if(error)*error="Unsupported [Interface] directive: "+key;
                return false;
            }
        } else {
            if(key=="PublicKey") { if(seen_public){if(error)*error="Duplicate PublicKey.";return false;} parsed->peer_public_key=value;seen_public=true; }
            else if(key=="PresharedKey") parsed->preshared_key=value;
            else if(key=="Endpoint") {
                if(seen_endpoint){if(error)*error="Duplicate Endpoint.";return false;}
                const size_t colon=value.rfind(':');
                if(colon==std::string::npos || colon==0 || colon+1>=value.size()) { if(error)*error="Endpoint must be host:port.";return false; }
                char* endptr=nullptr; long port=std::strtol(value.c_str()+colon+1,&endptr,10);
                if(endptr==value.c_str()+colon+1 || *endptr!='\0' || port<1 || port>65535) { if(error)*error="Invalid Endpoint port.";return false; }
                parsed->endpoint=value.substr(0,colon); parsed->port=static_cast<uint16_t>(port); seen_endpoint=true;
            } else if(key=="AllowedIPs") {
                if(seen_allowed || value.find(',')!=std::string::npos || !ParseIPv4Cidr(value,&parsed->allowed_ip,&parsed->allowed_netmask)) { if(error)*error="AllowedIPs must contain exactly one IPv4 CIDR.";return false; }
                seen_allowed=true;
            } else if(key=="PersistentKeepalive") {
                char* endptr=nullptr; long seconds=std::strtol(value.c_str(),&endptr,10);
                if(endptr==value.c_str() || *endptr!='\0' || seconds<0 || seconds>65535) { if(error)*error="Invalid PersistentKeepalive.";return false; }
                parsed->keepalive=static_cast<uint16_t>(seconds);
            } else {
                if(error)*error="Unsupported [Peer] directive: "+key;
                return false;
            }
        }
    }
    if(!parsed->has_interface || !parsed->has_peer || !seen_address ||
       !seen_public || !seen_endpoint || !seen_allowed) {
        if(error)*error="Config requires [Interface] Address and [Peer] PublicKey, Endpoint, AllowedIPs.";
        return false;
    }
    return true;
}

void ProvisionTask(void*) {
    std::string device_id, ssid;
    if (!GetDeviceIdentity(&device_id, &ssid)) {
        ESP_LOGW(TAG, "Cannot determine Wi-Fi SSID/device ID; provisioning deferred");
        goto done;
    }
    {
        const std::string url = std::string(kBaseUrl) + "/" +
            UrlEncodePathSegment(device_id + "-" + ssid) + ".conf";
        HttpBody body;
        esp_http_client_config_t config{};
        config.url = url.c_str();
        config.event_handler = HttpEvent;
        config.user_data = &body;
        config.timeout_ms = 7000;
        config.buffer_size = 1024;
        config.disable_auto_redirect = true;
        esp_http_client_handle_t client = esp_http_client_init(&config);
        if (client == nullptr) {
            ESP_LOGW(TAG, "HTTP client initialization failed");
            goto done;
        }
        esp_http_client_set_method(client, HTTP_METHOD_GET);
        const esp_err_t result = esp_http_client_perform(client);
        const int status = esp_http_client_get_status_code(client);
        esp_http_client_cleanup(client);
        if (result != ESP_OK || status != 200 || body.too_large || body.data.empty()) {
            ESP_LOGI(TAG, "Provisioning file unavailable or invalid HTTP response (status=%d)", status);
            goto done;
        }
        if (body.data == g_last_applied_body) goto done;

        ParsedConfig cfg;
        std::string error;
        if (!ParseConfig(body.data, &cfg, &error)) {
            ESP_LOGW(TAG, "Rejected downloaded WireGuard config: %s", error.c_str());
            goto done;
        }
        if (cfg.private_key.empty()) {
            // An omitted PrivateKey reuses the locally generated/imported key.
            const auto current = WireGuardManager::GetInstance().GetPortalConfig();
            if (!current.has_private_key) {
                ESP_LOGW(TAG, "Downloaded config omits PrivateKey but Moji has no stored key");
                goto done;
            }
        }
        if (!WireGuardManager::GetInstance().ApplyProvisionedConfig(
                cfg.address, cfg.interface_netmask, cfg.private_key, cfg.endpoint, cfg.port,
                cfg.peer_public_key, cfg.preshared_key, cfg.allowed_ip, cfg.allowed_netmask,
                cfg.keepalive, &error)) {
            ESP_LOGW(TAG, "Downloaded WireGuard config was not applied: %s", error.c_str());
            goto done;
        }
        g_last_applied_body = body.data;
        ESP_LOGI(TAG, "Applied WireGuard profile for current Wi-Fi network (private keys omitted from logs)");
    }
done:
    {
        std::lock_guard<std::mutex> lock(g_provision_mutex);
        g_task_running = false;
    }
    vTaskDelete(nullptr);
}
}  // namespace

void AutoProvisioningTick() {
    wifi_ap_record_t ap_info{};
    if (esp_wifi_sta_get_ap_info(&ap_info) != ESP_OK) return;
    // Respect an explicit user disable once a complete profile is already configured.
    const auto current = WireGuardManager::GetInstance().GetPortalConfig();
    if (!current.enabled && !current.address.empty() && !current.endpoint.empty() &&
        !current.peer_public_key.empty() && !current.allowed_ip.empty() &&
        !current.allowed_netmask.empty()) return;
    const int64_t now = esp_timer_get_time();
    std::lock_guard<std::mutex> lock(g_provision_mutex);
    if (g_task_running || (g_last_poll_us != 0 && now - g_last_poll_us < kPollIntervalUs)) return;
    g_last_poll_us = now;
    g_task_running = true;
    if (xTaskCreate(ProvisionTask, "moji_wg_prov", 8192, nullptr, 3, nullptr) != pdPASS) {
        g_task_running = false;
        ESP_LOGW(TAG, "Could not start provisioning task");
    }
}
}  // namespace moji_wireguard
