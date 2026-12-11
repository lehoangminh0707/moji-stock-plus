# WireGuard cho Movecall Moji ESP32-S3

> Nhánh triển khai: \`feature/moji-wireguard\`. Đây là WireGuard Client tùy chọn cho Moji; không phải VPN Server.

## Thiết kế

- Dependency: \`esphome/wireguard 0.4.8\` từ ESP Component Registry.
- Mục tiêu build: XiaoZhi \`v2.6.0\`, ESP-IDF \`v6.0.2\`, board \`movecall/moji-esp32s3\`.
- VPN mặc định **OFF**. Phải cấu hình và chủ động bật qua MCP.
- Chỉ một peer và một AllowedIP subnet ở bản đầu.
- Không gọi \`esp_wireguard_set_default()\`; Internet cho Alexa/XiaoZhi tiếp tục dùng Wi-Fi STA.
- Không tạo task FreeRTOS mới. State machine được tick mỗi giây trong \`Application::Run()\`.
- Các API WireGuard thao tác lwIP chạy trong TCP/IP task thông qua \`tcpip_callback_wait()\`; không chạy trong Audio/VAD callback.
- Chờ Wi-Fi STA và system clock đã đồng bộ trước khi khởi tạo tunnel. DNS endpoint được phân giải qua lwIP.
- Keepalive mặc định 25 giây; retry endpoint/connection mỗi 5 giây; kiểm tra peer handshake mỗi 5 giây.
- Private key và preshared key không được ghi log, nhưng được lưu trong NVS để giữ cấu hình qua reboot.

## Lưu ý định tuyến quan trọng

ESP WireGuard/lwIP trên ESP32 không cung cấp bảng static route tùy ý như Linux. Route outbound được suy ra từ \`address/netmask\` của WireGuard interface. \`allowed_ip/allowed_netmask\` là danh sách IP được phép qua peer, không tự tạo route cho mọi subnet.

Vì vậy:

1. Chọn \`address/netmask\` sao cho subnet cần truy cập nằm trong mạng được bao phủ bởi tunnel interface.
2. \`allowed_ip/allowed_netmask\` phải nằm trong subnet đó.
3. Không dùng netmask \`0.0.0.0\`: firmware chủ động từ chối cấu hình này để tránh Full Tunnel.
4. Tránh subnet VPN trùng với subnet Wi-Fi đang dùng. Nếu trùng, lwIP có thể chọn route ngoài ý muốn.
5. Router/VPS WireGuard phía server phải có peer entry tương ứng, forwarding và route về mạng đích.

Ví dụ minh họa cấu hình IP (không phải key thực):

- Tunnel address: \`10.44.0.20\`
- Tunnel netmask: \`255.255.0.0\`
- Allowed IP: \`10.44.0.0\`
- Allowed netmask: \`255.255.0.0\`

Ví dụ trên chỉ minh họa điều kiện route/netmask của firmware; cần thiết kế địa chỉ thực tế khớp với topology WireGuard Server và không trùng mạng Wi-Fi. Muốn truy cập một LAN khác (ví dụ \`192.168.50.0/24\`) thì cần đặt tunnel address/netmask sao cho subnet đó nằm trong vùng route; bản MVP hiện tại không cài route CIDR tùy ý.

## MCP tools

### 1. Cấu hình

Tool: \`self.wireguard.configure\`

Các tham số:

| Tham số | Ý nghĩa |
|---|---|
| \`address\` | IPv4 tunnel address của Moji |
| \`netmask\` | Netmask của WireGuard interface |
| \`private_key\` | Private key của Moji (Base64 44 ký tự) |
| \`endpoint\` | Hostname hoặc IPv4 của WireGuard Server |
| \`peer_port\` | UDP port server, mặc định 51820 |
| \`peer_public_key\` | Public key của server |
| \`preshared_key\` | PSK tùy chọn; để rỗng nếu không dùng |
| \`allowed_ip\` | Network IP được peer cho phép |
| \`allowed_netmask\` | Netmask của AllowedIP |
| \`keepalive_seconds\` | Keepalive, mặc định 25; 0 để tắt |

Cấu hình được lưu nhưng VPN vẫn OFF cho tới khi bật riêng.

### 2. Bật hoặc tắt

Tool: \`self.wireguard.control\`

\`\`\`json
{"action":"enable"}
{"action":"disable"}
{"action":"status"}
\`\`\`

### 3. Xem trạng thái

Tool: \`self.wireguard.status\`

Trạng thái có thể là \`disabled\`, \`not_configured\`, \`waiting_for_wifi\`, \`waiting_for_time_sync\`, \`resolving_endpoint\`, \`handshaking\`, \`connected\`, \`initialization_error\` hoặc \`connect_error\`.

Status không trả về private key hay preshared key.

## Bảo mật

- NVS mặc định không đồng nghĩa với NVS Encryption. Khi triển khai thật, nên bật NVS Encryption/Flash Encryption theo quy trình bảo mật ESP-IDF.
- Chỉ gửi private/PSK qua MCP endpoint đáng tin cậy và có bảo vệ transport/authentication.
- Không commit key thật vào Git, file \`.env\`, README hoặc log.
- Dùng key riêng cho từng thiết bị Moji và có kế hoạch rotate/revoke key.

## Kiểm thử

1. Build sạch trong Docker với ESP-IDF 6.0.2.
2. Flash firmware; xác nhận WireGuard vẫn OFF sau lần boot đầu tiên.
3. Gọi \`self.wireguard.configure\` với peer thử nghiệm.
4. Gọi status; xác nhận key không xuất hiện trong phản hồi hoặc log.
5. Bật WireGuard; xác nhận status chuyển qua resolving/handshaking rồi connected.
6. Truy cập một dịch vụ nằm trong subnet được định tuyến qua VPN.
7. Xác nhận Alexa/XiaoZhi vẫn truy cập Internet trực tiếp khi VPN bật.
8. Tắt/bật Wi-Fi; xác nhận VPN tự khôi phục sau khi Wi-Fi và clock sẵn sàng.
9. Tắt WireGuard; xác nhận truy cập Internet và Alexa vẫn hoạt động.
10. So sánh nhận diện wake word, thời gian mở audio channel và độ trễ TTS khi VPN OFF/ON.

**Tình trạng hiện tại:** đã tạo mã tích hợp và patcher. Chưa có kết quả clean Docker build, handshake với server thật, hoặc kiểm thử trên phần cứng Moji; không được xem nhánh này là firmware đã xác nhận hoạt động cho tới khi hoàn tất các bước trên.
