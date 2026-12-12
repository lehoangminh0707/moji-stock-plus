#include "moji_wireguard.h"

#include <array>
#include <ctime>
#include <cstring>
#include <mutex>
#include <sodium.h>
#include <utility>
#include <sstream>

#include "esp_log.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "moji_wireguard.h"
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

bool DecodeWireGuardKey(const std::string& value,
                        std::array<unsigned char, crypto_box_SECRETKEYBYTES>* decoded) {
    if (decoded == nullptr || value.size() != 44 || sodium_init() < 0) {
        return false;
    }
    size_t decoded_length = 0;
    const int result = sodium_base642bin(
        decoded->data(), decoded->size(), value.data(), value.size(),
        nullptr, &decoded_length, nullptr, sodium_base64_VARIANT_ORIGINAL);
    return result == 0 && decoded_length == crypto_box_SECRETKEYBYTES;
}

std::string EncodeWireGuardKey(const unsigned char* bytes, size_t length) {
    std::array<char, sodium_base64_ENCODED_LEN(crypto_box_PUBLICKEYBYTES,
                                               sodium_base64_VARIANT_ORIGINAL)> encoded{};
    if (bytes == nullptr || length != crypto_box_PUBLICKEYBYTES || sodium_init() < 0 ||
        sodium_bin2base64(encoded.data(), encoded.size(), bytes, length,
                          sodium_base64_VARIANT_ORIGINAL) == nullptr) {
        return {};
    }
    return std::string(encoded.data());
}

bool GenerateWireGuardKeypair(std::string* private_key, std::string* public_key) {
    if (private_key == nullptr || public_key == nullptr || sodium_init() < 0) {
        return false;
    }
    std::array<unsigned char, crypto_box_PUBLICKEYBYTES> public_bytes{};
    std::array<unsigned char, crypto_box_SECRETKEYBYTES> private_bytes{};
    const int result = crypto_box_keypair(public_bytes.data(), private_bytes.data());
    if (result == 0) {
        *private_key = EncodeWireGuardKey(private_bytes.data(), private_bytes.size());
        *public_key = EncodeWireGuardKey(public_bytes.data(), public_bytes.size());
    }
    sodium_memzero(private_bytes.data(), private_bytes.size());
    sodium_memzero(public_bytes.data(), public_bytes.size());
    return result == 0 && !private_key->empty() && !public_key->empty();
}

std::string DeriveWireGuardPublicKey(const std::string& private_key) {
    std::array<unsigned char, crypto_box_SECRETKEYBYTES> private_bytes{};
    std::array<unsigned char, crypto_box_PUBLICKEYBYTES> public_bytes{};
    if (!DecodeWireGuardKey(private_key, &private_bytes)) {
        sodium_memzero(private_bytes.data(), private_bytes.size());
        return {};
    }
    const int result = crypto_scalarmult_curve25519_base(public_bytes.data(),
                                                         private_bytes.data());
    const std::string encoded = result == 0
                                    ? EncodeWireGuardKey(public_bytes.data(), public_bytes.size())
                                    : std::string{};
    sodium_memzero(private_bytes.data(), private_bytes.size());
    sodium_memzero(public_bytes.data(), public_bytes.size());
    return encoded;
}

bool IsWireGuardKey(const std::string& value) {
    std::array<unsigned char, crypto_box_SECRETKEYBYTES> decoded{};
    const bool valid = DecodeWireGuardKey(value, &decoded);
    sodium_memzero(decoded.data(), decoded.size());
    return valid;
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
    key_mode_ = settings.GetString("key_mode");
    if (key_mode_ != "generated" && key_mode_ != "manual") {
        key_mode_ = config_.private_key.empty() ? "generated" : "manual";
    }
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
    key_mode_ = "manual";  // MCP configure supplies an explicit private key.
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
        settings.SetString("key_mode", key_mode_);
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

bool WireGuardManager::EnsureGeneratedKeypair(std::string* error) {
    std::lock_guard<std::mutex> lock(ManagerMutex());
    if (key_mode_ != "generated") {
        if (error != nullptr) {
            *error = "Manual key mode is selected; enter a private key in the portal.";
        }
        return !config_.private_key.empty();
    }
    if (!config_.private_key.empty()) {
        return true;
    }

    std::string private_key;
    std::string public_key;
    if (!GenerateWireGuardKeypair(&private_key, &public_key)) {
        if (error != nullptr) {
            *error = "Could not generate a WireGuard keypair using the device random source.";
        }
        return false;
    }
    config_.private_key = private_key;
    {
        Settings settings(SETTINGS_NS, true);
        settings.SetString("private_key", config_.private_key);
        settings.SetString("key_mode", key_mode_);
    }
    ESP_LOGI(TAG, "Generated and stored a WireGuard keypair; private key is not logged");
    return true;
}

PortalConfigSnapshot WireGuardManager::GetPortalConfig() {
    std::lock_guard<std::mutex> lock(ManagerMutex());
    PortalConfigSnapshot snapshot{};
    snapshot.enabled = enabled_;
    snapshot.key_mode = key_mode_;
    snapshot.address = config_.address;
    snapshot.netmask = config_.netmask;
    snapshot.endpoint = config_.endpoint;
    snapshot.peer_port = config_.peer_port;
    snapshot.peer_public_key = config_.peer_public_key;
    snapshot.allowed_ip = config_.allowed_ip;
    snapshot.allowed_netmask = config_.allowed_netmask;
    snapshot.keepalive_seconds = config_.keepalive_seconds;
    snapshot.has_private_key = !config_.private_key.empty();
    snapshot.has_preshared_key = !config_.preshared_key.empty();
    snapshot.public_key = DeriveWireGuardPublicKey(config_.private_key);
    return snapshot;
}

bool WireGuardManager::SavePortalConfig(const PortalConfigSnapshot& requested,
                                        const std::string& manual_private_key,
                                        bool private_key_submitted,
                                        const std::string& preshared_key,
                                        bool preshared_key_submitted,
                                        std::string* error) {
    auto fail = [error](const char* message) {
        if (error != nullptr) {
            *error = message;
        }
        return false;
    };

    if (requested.key_mode != "generated" && requested.key_mode != "manual") {
        return fail("Select either automatic key generation or manual private-key entry.");
    }

    Config current;
    std::string current_key_mode;
    {
        std::lock_guard<std::mutex> lock(ManagerMutex());
        current = config_;
        current_key_mode = key_mode_;
    }

    std::string selected_private_key;
    if (requested.key_mode == "generated") {
        if (current_key_mode == "generated" && !current.private_key.empty()) {
            selected_private_key = current.private_key;
        } else {
            std::string generated_public_key;
            if (!GenerateWireGuardKeypair(&selected_private_key, &generated_public_key)) {
                return fail("Could not generate a WireGuard keypair.");
            }
        }
    } else if (private_key_submitted && !manual_private_key.empty()) {
        selected_private_key = manual_private_key;
    } else if (current_key_mode == "manual" && !current.private_key.empty()) {
        // The portal never sends a stored private key back to the browser.
        selected_private_key = current.private_key;
    } else {
        return fail("Enter the Moji private key for manual mode, or choose automatic generation.");
    }

    const std::string derived_public_key = DeriveWireGuardPublicKey(selected_private_key);
    if (derived_public_key.empty()) {
        return fail("The Moji private key must be a valid Base64-encoded 32-byte WireGuard key.");
    }

    Config next;
    next.address = requested.address;
    next.netmask = requested.netmask;
    next.private_key = selected_private_key;
    next.endpoint = requested.endpoint;
    next.peer_port = requested.peer_port;
    next.peer_public_key = requested.peer_public_key;
    next.preshared_key = preshared_key_submitted ? preshared_key : current.preshared_key;
    next.allowed_ip = requested.allowed_ip;
    next.allowed_netmask = requested.allowed_netmask;
    next.keepalive_seconds = requested.keepalive_seconds;

    if (!next.preshared_key.empty() && !IsWireGuardKey(next.preshared_key)) {
        return fail("The Preshared Key must be a valid Base64-encoded 32-byte key.");
    }

    const bool complete = !next.address.empty() && !next.netmask.empty() &&
                          !next.endpoint.empty() && !next.peer_public_key.empty() &&
                          !next.allowed_ip.empty() && !next.allowed_netmask.empty();
    if (requested.enabled && !complete) {
        return fail("Complete the VPN address, netmask, server endpoint, server public key, and Allowed IP fields before enabling VPN.");
    }

    if (complete) {
        if (!Configure(next.address, next.netmask, next.private_key, next.endpoint,
                       next.peer_port, next.peer_public_key, next.preshared_key,
                       next.allowed_ip, next.allowed_netmask, next.keepalive_seconds, error)) {
            return false;
        }
        {
            std::lock_guard<std::mutex> lock(ManagerMutex());
            key_mode_ = requested.key_mode;
            Settings settings(SETTINGS_NS, true);
            settings.SetString("key_mode", key_mode_);
        }
    } else {
        // Allow saving a keypair and an incomplete VPN draft without enabling the tunnel.
        std::lock_guard<std::mutex> lock(ManagerMutex());
        if (initialized_) {
            RunOnTcpip(Operation::Disconnect);
        }
        ResetRuntimeState();
        config_ = std::move(next);
        key_mode_ = requested.key_mode;
        configured_ = false;
        enabled_ = false;
        state_ = "not_configured";
        Settings settings(SETTINGS_NS, true);
        settings.SetString("address", config_.address);
        settings.SetString("netmask", config_.netmask);
        settings.SetString("private_key", config_.private_key);
        settings.SetString("key_mode", key_mode_);
        settings.SetString("endpoint", config_.endpoint);
        settings.SetInt("peer_port", config_.peer_port);
        settings.SetString("peer_public_key", config_.peer_public_key);
        settings.SetString("preshared_key", config_.preshared_key);
        settings.SetString("allowed_ip", config_.allowed_ip);
        settings.SetString("allowed_mask", config_.allowed_netmask);
        settings.SetInt("keepalive", config_.keepalive_seconds);
        settings.SetBool("enabled", false);
    }

    if (requested.enabled) {
        return Enable(error);
    }
    Disable();
    return true;
}

bool WireGuardManager::ApplyProvisionedConfig(const std::string& address,
                                                     const std::string& netmask,
                                                     const std::string& file_private_key,
                                                     const std::string& endpoint,
                                                     uint16_t peer_port,
                                                     const std::string& peer_public_key,
                                                     const std::string& preshared_key,
                                                     const std::string& allowed_ip,
                                                     const std::string& allowed_netmask,
                                                     uint16_t keepalive_seconds,
                                                     std::string* error) {
    std::string selected_private_key = file_private_key;
    std::string previous_key_mode;
    if (selected_private_key.empty()) {
        {
            std::lock_guard<std::mutex> lock(ManagerMutex());
            selected_private_key = config_.private_key;
            previous_key_mode = key_mode_;
        }
        if (selected_private_key.empty()) {
            if (previous_key_mode == "manual") {
                if (error != nullptr) *error = "The downloaded profile omits PrivateKey and no local manual key is stored.";
                return false;
            }
            if (!EnsureGeneratedKeypair(error)) return false;
            std::lock_guard<std::mutex> lock(ManagerMutex());
            selected_private_key = config_.private_key;
            previous_key_mode = key_mode_;
        }
    }

    if (!Configure(address, netmask, selected_private_key, endpoint, peer_port,
                   peer_public_key, preshared_key, allowed_ip, allowed_netmask,
                   keepalive_seconds, error)) {
        return false;
    }
    {
        std::lock_guard<std::mutex> lock(ManagerMutex());
        key_mode_ = file_private_key.empty() ? previous_key_mode : "manual";
        Settings settings(SETTINGS_NS, true);
        settings.SetString("key_mode", key_mode_);
    }
    return Enable(error);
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
    AutoProvisioningTick();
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
