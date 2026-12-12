#pragma once

#include <cstdint>
#include <string>

#include <esp_wireguard.h>

namespace moji_wireguard {

struct PortalConfigSnapshot {
    bool enabled = false;
    std::string key_mode = "generated";
    std::string address;
    std::string netmask;
    std::string endpoint;
    uint16_t peer_port = 51820;
    std::string peer_public_key;
    std::string allowed_ip;
    std::string allowed_netmask;
    uint16_t keepalive_seconds = 25;
    std::string public_key;
    bool has_private_key = false;
    bool has_preshared_key = false;
};

class WireGuardManager {
public:
    static WireGuardManager& GetInstance();

    bool Configure(const std::string& address,
                   const std::string& netmask,
                   const std::string& private_key,
                   const std::string& endpoint,
                   uint16_t peer_port,
                   const std::string& peer_public_key,
                   const std::string& preshared_key,
                   const std::string& allowed_ip,
                   const std::string& allowed_netmask,
                   uint16_t keepalive_seconds,
                   std::string* error = nullptr);

    // Portal setup: generate a persistent device keypair or import an existing private key.
    bool EnsureGeneratedKeypair(std::string* error = nullptr);
    PortalConfigSnapshot GetPortalConfig();
    bool SavePortalConfig(const PortalConfigSnapshot& requested,
                          const std::string& manual_private_key,
                          bool private_key_submitted,
                          const std::string& preshared_key,
                          bool preshared_key_submitted,
                          std::string* error = nullptr);

    bool ApplyProvisionedConfig(const std::string& address,
                               const std::string& netmask,
                               const std::string& file_private_key,
                               const std::string& endpoint,
                               uint16_t peer_port,
                               const std::string& peer_public_key,
                               const std::string& preshared_key,
                               const std::string& allowed_ip,
                               const std::string& allowed_netmask,
                               uint16_t keepalive_seconds,
                               std::string* error = nullptr);

    bool Enable(std::string* error = nullptr);
    void Disable();
    void Tick();

    std::string BuildStatusSummary();

private:
    WireGuardManager();

    struct Config {
        std::string address;
        std::string netmask;
        std::string private_key;
        std::string endpoint;
        uint16_t peer_port = 51820;
        std::string peer_public_key;
        std::string preshared_key;
        std::string allowed_ip;
        std::string allowed_netmask;
        uint16_t keepalive_seconds = 25;
    };

    enum class Operation : uint8_t {
        Initialize,
        Connect,
        Disconnect,
        PeerStatus,
    };

    struct TcpipRequest {
        WireGuardManager* manager = nullptr;
        Operation operation = Operation::Initialize;
        int result = -1;
    };

    static void TcpipOperation(void* context);
    int RunOnTcpip(Operation operation);

    bool LoadConfig();
    bool IsConfigured() const;
    bool IsWifiConnected() const;
    bool IsSystemClockReady() const;
    void ResetRuntimeState();

    Config config_;
    std::string key_mode_ = "generated";
    bool enabled_ = false;
    bool configured_ = false;
    bool initialized_ = false;
    bool connect_started_ = false;
    bool connect_attempted_ = false;
    bool peer_up_ = false;
    std::string state_ = "disabled";
    int64_t last_attempt_seconds_ = 0;
    int64_t last_status_seconds_ = 0;

    wireguard_config_t wg_config_{};
    wireguard_ctx_t wg_context_{};
};

// Called from the existing one-second application tick. Network I/O runs in its own task.
void AutoProvisioningTick();

}  // namespace moji_wireguard
