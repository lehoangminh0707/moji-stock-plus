# Movecall Moji Smart Display + Alexa Wake Word

Bộ build Docker cho **Movecall Moji ESP32-S3**, dựa trên `78/xiaozhi-esp32` tag `v2.6.0`.

## 1. Phạm vi

Bản này giữ nguyên board driver, LCD GC9A01, audio ES8311, GPIO, partition, audio pipeline, giao thức và OTA của upstream. Overlay chỉ thay lớp display Moji đang được khởi tạo từ `SpiLcdDisplay` sang lớp `CustomLcdDisplay` đã có trong board source, rồi mở rộng UI/MCP.

### Moji Smart Display

- Digital Clock: giờ và ngày theo thời gian hệ thống; đặt timezone mặc định `ICT-7` khi môi trường chưa đặt `TZ`.
- Analog Clock: mặt đồng hồ kim, cập nhật mỗi giây.
- Weather Page: nhiệt độ, độ ẩm, gió và tình trạng thời tiết.
- Assistant Page: ẩn dashboard để trở về màn hình trợ lý gốc.
- Page Manager: chuyển trang bằng MCP; tùy chọn tự chuyển trang 10–120 giây.
- Giữ lớp trên cùng của XiaoZhi (Wi-Fi, trạng thái, hội thoại và cảnh báo pin) phía trên dashboard.

**Lưu ý thời tiết:** firmware không tự gọi Internet/API thời tiết trong bản này. Backend/Home Assistant gửi số liệu vào Moji qua MCP tool `self.display.set_weather`.

**Lưu ý đồng hồ:** thời gian lấy từ system clock của firmware. Cần bảo đảm thiết bị đồng bộ giờ qua mạng/NTP. Múi giờ mặc định là Việt Nam UTC+7 nếu chưa có `TZ` khác.

### Wake Word

Mặc định chọn model **`wn9_alexa`** – câu đánh thức **“Alexa”**, tương thích ESP32-S3 theo danh sách WakeNet được cung cấp cho dự án. Đây là model ESP-SR, không phải MicroWakeWord.

### MCP tools được bổ sung

| Tool | Tham số | Chức năng |
|---|---|---|
| `self.display.set_page` | `page`: `digital`, `analog`, `weather`, `assistant` | Chọn trang |
| `self.display.next_page` | Không có | Chuyển trang kế tiếp |
| `self.display.set_auto_rotate` | `enabled`, `interval_seconds` (10–120, mặc định 20) | Tự chuyển trang |
| `self.display.set_weather` | `city`, `temperature_c`, `humidity`, `wind_kmh`, `condition` | Cập nhật dữ liệu thời tiết |
| `self.display.set_emotion` | `emotion` | Đổi emotion theo danh sách allowlist |

`set_emotion` giữ lại 21 tên cảm xúc được khai báo trong patch. Việc hiển thị từng resource còn phụ thuộc emoji/image/glyph được đóng gói trong asset của firmware; tool báo lỗi nếu resource không tồn tại.

## WireGuard VPN Client (nhánh thử nghiệm)

Nhánh `feature/moji-wireguard` bổ sung WireGuard Client tùy chọn cho Moji ESP32-S3. VPN mặc định OFF cho tới khi người dùng bật hoặc Auto Provisioning nhận được profile hợp lệ; không thay đổi default network interface và không can thiệp AudioService/WakeNet. HTTP downloader chạy trong một FreeRTOS task riêng.

- Cấu hình trong Wi-Fi captive portal hiện có: nhóm **WireGuard VPN** trong Advanced Settings.
- Hai chế độ quản lý key: **tự sinh Private/Public Key trên Moji** hoặc **nhập Private Key thủ công**.
- Public Key của Moji được hiển thị qua nút Copy để thêm Peer trên WireGuard Server; Private Key và PSK đã lưu không được trả về trang Setup.
- MCP: `self.wireguard.configure`, `self.wireguard.control`, `self.wireguard.status`.
- Tự tải WireGuard profile .conf qua HTTP theo MAC Wi-Fi STA + SSID: /wg/{DEVICE_ID}-{SSID}.conf; hỗ trợ PrivateKey trong file hoặc dùng key lưu trên Moji.
- File được parse/validate trước khi apply; tải lỗi không ghi đè profile hợp lệ. HTTP polling chạy ở task riêng, mỗi 60 giây.
- Chờ Wi-Fi và system clock đồng bộ trước khi khởi tạo tunnel.
- Hỗ trợ một peer và một AllowedIP IPv4 subnet trong bản đầu.
- Không chấp nhận netmask `0.0.0.0` để tránh Full Tunnel.
- Key được lưu NVS; bật NVS/Flash Encryption khi triển khai thật.

**Giới hạn định tuyến:** ESP WireGuard trên lwIP không có static route CIDR tùy ý. Outbound route được suy ra từ `address/netmask`; subnet AllowedIP phải được bao phủ bởi mạng đó. Đọc [WIREGUARD_VI.md](WIREGUARD_VI.md) trước khi cấp cấu hình thật.

Tích hợp Portal, key management và HTTP Auto Provisioning đã được thêm vào mã/patcher; chưa có clean Docker build, HTTP server thật, handshake hoặc thử nghiệm phần cứng. Không xem đây là firmware đã xác nhận production trước các bước kiểm thử đó.

## 2. Yêu cầu máy build

- Docker Engine hoặc Docker Desktop.
- Docker Compose v2 (`docker compose`).
- Kết nối Internet lần đầu để tải image ESP-IDF, source GitHub và managed components.
- Nên có ít nhất 15 GB dung lượng trống cho Docker image, source và build cache.

Docker base mặc định: `espressif/idf:v6.0.2`. Có thể đổi bằng `IDF_IMAGE` trong `.env`, nhưng nên giữ đúng phiên bản đã pin khi tái lập build.

## 3. Build lần đầu

Linux/macOS/WSL:

```bash
unzip movecall-moji-smart-display-alexa-docker.zip
cd moji-stock-plus
cp .env.example .env
mkdir -p source output

docker compose build
docker compose run --rm moji-builder
```

Windows PowerShell:

```powershell
Expand-Archive .\movecall-moji-smart-display-alexa-docker.zip -DestinationPath .
Set-Location .\moji-stock-plus
Copy-Item .env.example .env
New-Item -ItemType Directory -Force source, output | Out-Null

docker compose build
docker compose run --rm moji-builder
```

Lần đầu Docker cần tải image ESP-IDF có dung lượng lớn. Build có thể mất thời gian tùy máy và tốc độ mạng.

Script sẽ:

1. Clone tag `v2.6.0` và submodules vào `source/` nếu thư mục còn trống.
2. Nếu `source/` đã là Git checkout, đưa nó về đúng tag (các thay đổi cục bộ trong checkout này sẽ bị reset).
3. Áp dụng overlay Moji Smart Display.
4. Chọn ESP32-S3, resolve managed components và xác nhận model Wake Word.
5. Build bằng `scripts/build.py` của upstream.
6. Gom ZIP/merged binary, cấu hình, patch, commit và checksum vào `output/`.

Không đặt source đã tự chỉnh sửa vào `source/` nếu muốn giữ thay đổi đó; build script chủ động reset checkout để bảo đảm build tái lập. Hãy tạo fork/nhánh riêng nếu muốn chỉnh sâu upstream.

## 4. Chọn Wake Word hoặc ngôn ngữ

Sửa `.env` trước khi chạy build:

```ini
SOURCE_TAG=v2.6.0
IDF_IMAGE=espressif/idf:v6.0.2
BOARD=movecall/moji-esp32s3
BUILD_NAME=movecall-moji-esp32s3
LANGUAGE=vi-VN
WAKE_WORD=wn9_alexa
```

Ví dụ đổi sang Hi ESP:

```ini
WAKE_WORD=wn9_hiesp
```

Hoặc Jarvis:

```ini
WAKE_WORD=wn9_jarvis_tts
```

Sau đó:

```bash
docker compose run --rm moji-builder
```

`WAKE_WORD` phải là model có target `esp32s3` trong ESP-SR component đang được source tag sử dụng. Có thể xem danh sách trong `output/wake-words.txt` sau khi build helper đã resolve component. Với tag này, model phải được ESP-SR component nhận diện cho target `esp32s3`; bảng model bạn cung cấp liệt kê `wn9_alexa` là tương thích.

## 5. Kết quả

```text
output/
├── build.log
├── boards.txt
├── wake-words.txt
├── firmware-details.txt
├── source-tag.txt
├── source-commit.txt
├── wake-word.txt
├── language.txt
├── moji-smart-display-source.patch
├── SHA256SUMS.txt
└── firmware/
    ├── v2.6.0_movecall-moji-esp32s3.zip
    └── moji-smart-display-merged.bin
```

Tên và số lượng file thực tế tùy output của upstream build helper.

Kiểm tra checksum:

```bash
cd output
sha256sum -c SHA256SUMS.txt
```

**Không dùng `merged.bin` làm OTA image.** Merged binary là ảnh flash tổng hợp; OTA phải dùng application binary đúng định dạng/partition. Giữ nguyên quy trình flash được đóng gói trong release upstream hoặc dùng ESP-IDF/esptool với cấu hình flash đúng của thiết bị.

## 6. Gọi MCP tool

Chọn trang đồng hồ số:

```json
{"name":"self.display.set_page","arguments":{"page":"digital"}}
```

Chọn đồng hồ kim:

```json
{"name":"self.display.set_page","arguments":{"page":"analog"}}
```

Cập nhật dữ liệu thời tiết (ví dụ):

```json
{"name":"self.display.set_weather","arguments":{"city":"Ho Chi Minh","temperature_c":31,"humidity":72,"wind_kmh":12,"condition":"Partly cloudy"}}
```

Hiển thị trang thời tiết:

```json
{"name":"self.display.set_page","arguments":{"page":"weather"}}
```

Bật tự xoay trang 20 giây:

```json
{"name":"self.display.set_auto_rotate","arguments":{"enabled":true,"interval_seconds":20}}
```

Chuyển trang kế tiếp:

```json
{"name":"self.display.next_page","arguments":{}}
```

## 7. Cách hoạt động của dashboard

- Khi firmware vào trạng thái Standby, dashboard hiện trang đã chọn (mặc định Digital).
- Khi kết nối, nghe hoặc phát câu trả lời, dashboard ẩn để trả quyền hiển thị cho giao diện hội thoại XiaoZhi.
- Khi trở lại Standby, dashboard xuất hiện lại.
- Dashboard và auto-rotate tạm dừng khi UI đang hiển thị emotion khác `neutral` hoặc nội dung chat; lệnh chọn trang chủ động qua MCP có thể bật lại dashboard.
- Auto-rotate chỉ chạy khi thiết bị Standby; bỏ qua trang Weather nếu chưa nhận được dữ liệu thời tiết.

## 8. Trạng thái kiểm thử và giới hạn

- Đã kiểm tra cú pháp Python của patcher, cú pháp shell, YAML Compose và chạy patcher hai lần trên fixture mô phỏng để xác nhận patch idempotent.
- Đã đối chiếu tên board, API display/MCP và WakeNet model với tag/source tài liệu upstream.
- **Chưa chạy Docker build hoặc biên dịch C++ trên toolchain ESP-IDF trong môi trường tạo gói này** do môi trường hiện tại không có Docker CLI và không tải được GitHub source vào container.
- Chưa flash hoặc xác nhận trên thiết bị Moji vật lý.
- Weather nhận dữ liệu qua MCP, chưa có HTTP client/API thời tiết riêng.
- Không thêm touchscreen gesture vì chưa xác nhận Moji có touch controller trong profile phần cứng.

Nếu build lỗi, gửi `output/build.log` và `output/moji-smart-display-source.patch` để chẩn đoán chính xác theo lỗi compiler/Kconfig.
