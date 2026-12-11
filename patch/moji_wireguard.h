#pragma once

#include <cstdint>
#include <string>

namespace moji_wireguard {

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
    bool enabled_ = false;
    bool configured_ = false;
    bool initialized_ = false;
    bool connect_started_ = false;
    bool peer_up_ = false;
    std::string state_ = "disabled";
    int64_t last_attempt_seconds_ = 0;
    int64_t last_status_seconds_ = 0;

    struct wireguard_config_storage;
    wireguard_config_storage* unused_storage_ = nullptr;
};

}  // namespace moji_wireguard
