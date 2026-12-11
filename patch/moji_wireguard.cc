#include "moji_wireguard.h"

#include <ctime>
#include <cstring>
#include <mutex>
#include <sstream>

#include "esp_log.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "lwip/err.h"
#include "lwip/ip4_addr.h"
#include "lwip/tcpip.h"
#include "settings.h"
#include <esp_wireguard.h>

namespace moji_wireguard {
namespace {
constexpr char TAG[] = "MojiWireGuard";
constexpr char SETTINGS_NS[] = "moji_wg";
constexpr int64_t kRetryIntervalSeconds = 5;
constexpr int64_t kStatusIntervalSeconds = 5;
constexpr time_t kMinimumValidEpoch = 1700000000;  // 2023-11-14 UTC

std::mutex& ManagerMutex() {
    static std::mutex mutex;
    return mutex;
}

bool IsIPv4(const std::string& value, ip4_addr_t* parsed = nullptr) {
    ip4_addr_t address{};
    if (value.empty() || ip4addr_aton(value.c_str(), &address) == 0) {
        return false;
    }
    if (parsed != nullptr) {
        *parsed = address;
    }
    return true;
}

bool IsWireGuardKey(const std::string& value) {
    return value.size() == 44 && value.back() == '=';
}

int64_t MonotonicSeconds() {
    return esp_timer_get_time() / 1000000;
}
}  // namespace

WireGuardManager& WireGuardManager::GetInstance() {
    static WireGuardManager instance;
    return instance;
}

WireGuardManager::WireGuardManager() {
    LoadConfig();
}

bool WireGuardManager::LoadConfig() {
    Settings settings(SETTINGS_NS, false);
    config_.address = settings.GetString("address");
    config_.netmask = settings.GetString("netmask");
    config_.private_key = settings.GetString("private_key");
    config_.endpoint = settings.GetString("endpoint");
    config_.peer_port = static_cast<uint16_t>(settings.GetInt("peer_port", 51820));
    config_.peer_public_key = settings.GetString("peer_public_key");
    config_.preshared_key = settings.GetString("preshared_key");
    config_.allowed_ip = settings.GetString("allowed_ip");
    config_.allowed_netmask = settings.GetString("allowed_mask");
    config_.keepalive_seconds = static_cast<uint16_t>(settings.GetInt("keepalive", 25));
    enabled_ = settings.GetBool("enabled", false);
    configured_ = IsConfigured();
    state_ = enabled_ ? (configured_ ? "waiting_for_wifi" : "not_configured") : "disabled";
    return configured_;
}

bool WireGuardManager::IsConfigured() const {
    return !config_.address.empty() &&
           !config_.netmask.empty() &&
           !config_.private_key.empty() &&
           !config_.endpoint.empty() &&
           !config_.peer_public_key.empty() &&
           !config_.allowed_ip.empty() &&
           !config_.allowed_netmask.empty();
}

bool WireGuardManager::Configure(const std::string& address,
                                 const std::string& netmask,
                                 const std::string& private_key,
                                 const std::string& endpoint,
                                 uint16_t peer_port,
                                 const std::string& peer_public_key,
                                 const std::string& preshared_key,
                                 const std::string& allowed_ip,
                                 const std::string& allowed_netmask,
                                 uint16_t keepalive_seconds,
                                 std::string* error) {
    auto fail = [error](const char* message) {
        if (error != nullptr) {
            *error = message;
        }
        return false;
    };

    ip4_addr_t tunnel_address{};
    ip4_addr_t tunnel_mask{};
    ip4_addr_t allowed_address{};
    ip4_addr_t allowed_mask{};
    if (!IsIPv4(address, &tunnel_address) ||
        !IsIPv4(netmask, &tunnel_mask) ||
        !IsIPv4(allowed_ip, &allowed_address) ||
        !IsIPv4(allowed_netmask, &allowed_mask)) {
        return fail("Invalid IPv4 address or netmask.");
    }
    if (netmask == "0.0.0.0" || allowed_netmask == "0.0.0.0") {
        return fail("0.0.0.0 netmask would route all traffic through VPN; full tunnel is disabled.");
    }
    if (!IsWireGuardKey(private_key) || !IsWireGuardKey(peer_public_key)) {
        return fail("WireGuard private_key and peer_public_key must be 44-character Base64 keys.");
    }
    if (!preshared_key.empty() && !IsWireGuardKey(preshared_key)) {
        return fail("preshared_key must be empty or a 44-character Base64 key.");
    }
    if (endpoint.empty() || endpoint.size() > 128 ||
        endpoint.find_first_of(" \r\n\t") != std::string::npos) {
        return fail("Endpoint must be a hostname or IPv4 address (1-128 characters).");
    }
    if (peer_port == 0) {
        return fail("peer_port must be between 1 and 65535.");
    }
    // The WireGuard component derives the outbound route from address/netmask.
    // Keep the configured AllowedIP inside that route and never install a default route.
    const uint32_t tunnel_network = ip4_addr_get_u32(&tunnel_address) &
                                   ip4_addr_get_u32(&tunnel_mask);
    const uint32_t allowed_network = ip4_addr_get_u32(&allowed_address) &
                                     ip4_addr_get_u32(&tunnel_mask);
    if (tunnel_network != allowed_network ||
        (ip4_addr_get_u32(&allowed_mask) & ip4_addr_get_u32(&tunnel_mask)) !=
            ip4_addr_get_u32(&tunnel_mask)) {
        return fail("allowed_ip must be inside the network covered by the tunnel address/netmask.");
    }

    std::lock_guard<std::mutex> lock(ManagerMutex());
    if (initialized_) {
        RunOnTcpip(Operation::Disconnect);
    }
    ResetRuntimeState();

    config_.address = address;
    config_.netmask = netmask;
    config_.private_key = private_key;
    config_.endpoint = endpoint;
    config_.peer_port = peer_port;
    config_.peer_public_key = peer_public_key;
    config_.preshared_key = preshared_key;
    config_.allowed_ip = allowed_ip;
    config_.allowed_netmask = allowed_netmask;
    config_.keepalive_seconds = keepalive_seconds;
    configured_ = true;
    state_ = enabled_ ? "waiting_for_wifi" : "disabled";

    // Settings commits on destruction. NVS encryption is recommended for production.
    {
        Settings settings(SETTINGS_NS, true);
        settings.SetString("address", config_.address);
        settings.SetString("netmask", config_.netmask);
        settings.SetString("private_key", config_.private_key);
        settings.SetString("endpoint", config_.endpoint);
        settings.SetInt("peer_port", config_.peer_port);
        settings.SetString("peer_public_key", config_.peer_public_key);
        settings.SetString("preshared_key", config_.preshared_key);
        settings.SetString("allowed_ip", config_.allowed_ip);
        settings.SetString("allowed_mask", config_.allowed_netmask);
        settings.SetInt("keepalive", config_.keepalive_seconds);
    }

    ESP_LOGI(TAG, "WireGuard configuration saved (keys are not logged)");
    return true;
}

bool WireGuardManager::Enable(std::string* error) {
    std::lock_guard<std::mutex> lock(ManagerMutex());
    if (!configured_ || !IsConfigured()) {
        if (error != nullptr) {
            *error = "WireGuard is not configured. Call self.wireguard.configure first.";
        }
        return false;
    }
    enabled_ = true;
    state_ = "waiting_for_wifi";
    last_attempt_seconds_ = 0;
    last_status_seconds_ = 0;
    {
        Settings settings(SETTINGS_NS, true);
        settings.SetBool("enabled", true);
    }
    return true;
}

void WireGuardManager::Disable() {
    std::lock_guard<std::mutex> lock(ManagerMutex());
    enabled_ = false;
    if (initialized_) {
        RunOnTcpip(Operation::Disconnect);
    }
    // Keep the initialized context: reconnecting to the same peer uses connect(),
    // not a second esp_wireguard_init() call.
    connect_started_ = false;
    connect_attempted_ = false;
    peer_up_ = false;
    last_attempt_seconds_ = 0;
    last_status_seconds_ = 0;
    state_ = "disabled";
    {
        Settings settings(SETTINGS_NS, true);
        settings.SetBool("enabled", false);
    }
}

bool WireGuardManager::IsWifiConnected() const {
    wifi_ap_record_t ap_info{};
    return esp_wifi_sta_get_ap_info(&ap_info) == ESP_OK;
}

bool WireGuardManager::IsSystemClockReady() const {
    return std::time(nullptr) >= kMinimumValidEpoch;
}

void WireGuardManager::ResetRuntimeState() {
    initialized_ = false;
    connect_started_ = false;
    connect_attempted_ = false;
    peer_up_ = false;
    last_attempt_seconds_ = 0;
    last_status_seconds_ = 0;
}

int WireGuardManager::RunOnTcpip(Operation operation) {
    TcpipRequest request{};
    request.manager = this;
    request.operation = operation;
    request.result = ESP_FAIL;

    const err_t callback_result = tcpip_callback_wait(&WireGuardManager::TcpipOperation, &request);
    if (callback_result != ERR_OK) {
        ESP_LOGW(TAG, "lwIP callback failed: %d", static_cast<int>(callback_result));
        return ESP_FAIL;
    }
    return request.result;
}

void WireGuardManager::TcpipOperation(void* context) {
    auto* request = static_cast<TcpipRequest*>(context);
    if (request == nullptr || request->manager == nullptr) {
        return;
    }

    auto& manager = *request->manager;
    switch (request->operation) {
        case Operation::Initialize: {
            std::memset(&manager.wg_config_, 0, sizeof(manager.wg_config_));
            manager.wg_config_.private_key = manager.config_.private_key.c_str();
            manager.wg_config_.public_key = manager.config_.peer_public_key.c_str();
            manager.wg_config_.preshared_key = manager.config_.preshared_key.empty()
                                                   ? nullptr
                                                   : manager.config_.preshared_key.c_str();
            manager.wg_config_.address = manager.config_.address.c_str();
            manager.wg_config_.netmask = manager.config_.netmask.c_str();
            manager.wg_config_.endpoint = manager.config_.endpoint.c_str();
            manager.wg_config_.port = manager.config_.peer_port;
            manager.wg_config_.persistent_keepalive = manager.config_.keepalive_seconds;
            std::memset(&manager.wg_context_, 0, sizeof(manager.wg_context_));
            request->result = esp_wireguard_init(&manager.wg_config_, &manager.wg_context_);
            break;
        }
        case Operation::Connect: {
            request->result = esp_wireguard_connect(&manager.wg_context_);
            if (request->result == ESP_OK) {
                request->result = esp_wireguard_add_allowed_ip(
                    &manager.wg_context_,
                    manager.config_.allowed_ip.c_str(),
                    manager.config_.allowed_netmask.c_str());
                if (request->result != ESP_OK) {
                    esp_wireguard_disconnect(&manager.wg_context_);
                }
            }
            break;
        }
        case Operation::Disconnect:
            request->result = manager.wg_context_.netif != nullptr
                                  ? esp_wireguard_disconnect(&manager.wg_context_)
                                  : ESP_OK;
            break;
        case Operation::PeerStatus:
            request->result = manager.wg_context_.netif != nullptr
                                  ? esp_wireguard_peer_is_up(&manager.wg_context_)
                                  : ESP_FAIL;
            break;
    }
}

void WireGuardManager::Tick() {
    std::lock_guard<std::mutex> lock(ManagerMutex());
    if (!enabled_) {
        return;
    }
    if (!configured_ || !IsConfigured()) {
        state_ = "not_configured";
        return;
    }

    if (!IsWifiConnected()) {
        if (initialized_ && connect_attempted_) {
            RunOnTcpip(Operation::Disconnect);
            connect_started_ = false;
            connect_attempted_ = false;
            peer_up_ = false;
            last_attempt_seconds_ = 0;
        }
        state_ = "waiting_for_wifi";
        return;
    }
    if (!IsSystemClockReady()) {
        state_ = "waiting_for_time_sync";
        return;
    }

    const int64_t now = MonotonicSeconds();
    if (!initialized_) {
        if (now - last_attempt_seconds_ < kRetryIntervalSeconds) {
            return;
        }
        last_attempt_seconds_ = now;
        const int result = RunOnTcpip(Operation::Initialize);
        if (result == ESP_OK) {
            initialized_ = true;
            state_ = "resolving_endpoint";
            last_attempt_seconds_ = 0;
        } else {
            state_ = "initialization_error";
            ESP_LOGW(TAG, "WireGuard initialization failed: %d", result);
        }
        return;
    }

    if (!connect_started_) {
        if (now - last_attempt_seconds_ < kRetryIntervalSeconds) {
            return;
        }
        last_attempt_seconds_ = now;
        const int result = RunOnTcpip(Operation::Connect);
        connect_attempted_ = true;
        if (result == ESP_OK) {
            connect_started_ = true;
            state_ = "handshaking";
            ESP_LOGI(TAG, "WireGuard connection started");
        } else if (result == ESP_ERR_RETRY) {
            state_ = "resolving_endpoint";
        } else {
            RunOnTcpip(Operation::Disconnect);
            // Keep the initialized config so the same peer can be retried with connect().
            connect_started_ = false;
            connect_attempted_ = false;
            state_ = "connect_error";
            ESP_LOGW(TAG, "WireGuard connect attempt failed: %d", result);
        }
        return;
    }

    if (now - last_status_seconds_ >= kStatusIntervalSeconds) {
        last_status_seconds_ = now;
        peer_up_ = RunOnTcpip(Operation::PeerStatus) == ESP_OK;
        state_ = peer_up_ ? "connected" : "handshaking";
    }
}

std::string WireGuardManager::BuildStatusSummary() {
    std::lock_guard<std::mutex> lock(ManagerMutex());
    std::ostringstream out;
    out << "WireGuard: " << state_
        << "; enabled=" << (enabled_ ? "true" : "false")
        << "; configured=" << (configured_ ? "true" : "false")
        << "; peer=" << (peer_up_ ? "up" : "not confirmed")
        << "; tunnel_subnet=" << (configured_ ? config_.address + "/" + config_.netmask : "none")
        << "; allowed_ip=" << (configured_ ? config_.allowed_ip + "/" + config_.allowed_netmask : "none")
        << "; endpoint=" << (configured_ ? config_.endpoint + ":" +
                              std::to_string(config_.peer_port) : "none")
        << ". Keys are never returned.";
    return out.str();
}

}  // namespace moji_wireguard
