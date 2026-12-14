# XiaoZhi Smart Display – Movecall Moji & Quandong S3

Bộ build Docker cho hai board **Movecall Moji ESP32-S3** và **Quandong ESP32-S3 2.8-inch SPI**, dựa trên `78/xiaozhi-esp32` tag `v2.6.0`.

## 1. Phạm vi

## Board và cấu hình build

| Board | Màn hình | Hướng hiển thị | Profile |
|---|---|---|---|
| Movecall Moji ESP32-S3 | GC9A01 tròn | 240×240 | `.env.moji` |
| Quandong / LCDWiki ES3C28P–ES3N28P | ILI9341 SPI 2.8 inch | 320×240 ngang | `.env.quandong` |

**Quandong S3:** build target upstream là `quandong/esp32-s3-spi-2.8`, tên build `quandong-s3-dev`. Firmware dùng đúng khởi tạo ILI9341, SPI, ES8311, I2S và GPIO của board Quandong. Firmware hiện chưa bật cảm ứng FT6336G; màn hình được dùng ở chế độ hiển thị và thao tác nút BOOT.

Build riêng cho Quandong:

```bash
cp .env.quandong .env
docker compose build --no-cache
set -o pipefail
docker compose run --rm moji-builder 2>&1 | tee build-quandong.log
```

Không dùng `.env.moji` khi build Quandong; biến `BOARD` phải là `quandong/esp32-s3-spi-2.8`.

Overlay thay lớp display được board khởi tạo từ `SpiLcdDisplay` sang `CustomLcdDisplay`, sau đó bổ sung UI/MCP. Cấu hình panel, chân GPIO, codec/audio I2S, partition, giao thức và OTA được giữ theo board source upstream tương ứng; không dùng pinout GC9A01 của Moji cho Quandong.

### Moji Smart Display

- Digital Clock: giờ và ngày theo thời gian hệ thống; đặt timezone mặc định `ICT-7` khi môi trường chưa đặt `TZ`.
- Analog Clock: mặt đồng hồ kim, cập nhật mỗi giây.
- Dashboard Digital: đồng hồ lớn, thứ/ngày dương, ngày âm, biểu tượng thời tiết, nhiệt độ, độ ẩm và gió.
- Weather Page: bố cục thời tiết hiện tại với biểu tượng, nhiệt độ nổi bật, mô tả, độ ẩm và tốc độ gió.
- Analog Page: mặt đồng hồ kim; màu nền biểu thị ngày tốt/xấu, màu kim biểu thị giờ tốt/xấu.
- Assistant Page: ẩn dashboard để trở về màn hình trợ lý gốc.
- Page Manager: chuyển trang bằng MCP; tùy chọn tự chuyển trang 10–120 giây.
- Giữ lớp trên cùng của XiaoZhi (Wi-Fi, trạng thái, hội thoại và cảnh báo pin) phía trên dashboard.

**Dữ liệu thời tiết:** `WeatherService` lấy thời tiết hiện tại từ OpenWeatherMap khi Wi-Fi đã kết nối và làm mới khoảng 30 phút/lần. Thành phố mặc định là Hồ Chí Minh; có thể đổi bằng `self.weather.set_city`. Backend/Home Assistant vẫn có thể chủ động gửi dữ liệu qua `self.display.set_weather`. Firmware hiện hiển thị nhiệt độ, mô tả thời tiết, độ ẩm và tốc độ gió; chưa có dự báo nhiều ngày.

**Lưu ý đồng hồ:** thời gian lấy từ system clock của firmware. Cần bảo đảm thiết bị đồng bộ giờ qua mạng/NTP. Múi giờ mặc định là Việt Nam UTC+7 nếu chưa có `TZ` khác.

### Wake Word

Mặc định chọn model **`wn9_alexa`** – câu đánh thức **“Alexa”**, tương thích ESP32-S3 theo danh sách WakeNet được cung cấp cho dự án. Đây là model ESP-SR, không phải MicroWakeWord.

### Thời gian chờ sau khi gọi Alexa

- Ở chế độ AutoStop mặc định của Moji, sau khi nghe câu đánh thức, thiết bị chờ tối đa **30 giây để người dùng bắt đầu nói**.
- Nếu không phát hiện giọng nói trong thời gian này, firmware đóng audio channel và trở về IDLE; WakeNet tiếp tục chờ câu đánh thức tiếp theo.
- Khi VAD đã phát hiện người dùng bắt đầu nói, bộ đếm 30 giây được vô hiệu hóa cho lượt đó. Server vẫn được phép xử lý ASR/LLM/TTS bình thường; không cắt câu trả lời đang phát.
- Timeout này không thay đổi timeout 120 giây dùng để kiểm tra tình trạng audio channel của protocol; cũng không áp dụng cho listening mode ManualStop/Realtime.

### MCP tools được bổ sung

| Tool | Tham số | Chức năng |
|---|---|---|
| `self.display.set_page` | `page`: `digital`, `analog`, `lunar`, `weather`, `emotion`, `assistant` | Chọn trang |
| `self.display.next_page` | Không có | Chuyển trang kế tiếp |
| `self.display.set_auto_rotate` | `enabled`, `interval_seconds` (10–120, mặc định 20) | Tự chuyển trang |
| `self.display.set_weather` | `city`, `temperature_c`, `humidity`, `wind_kmh`, `condition` | Cập nhật dữ liệu thời tiết |
| `self.display.set_emotion` | `emotion` | Đổi emotion theo danh sách allowlist |
| `self.pomodoro.control` | `action`, `task` tùy chọn | Điều khiển Pomodoro: start, pause, resume, confirm, stop, reset, status |

`set_emotion` giữ lại 21 tên cảm xúc được khai báo trong patch. Việc hiển thị từng resource còn phụ thuộc emoji/image/glyph được đóng gói trong asset của firmware; tool báo lỗi nếu resource không tồn tại.

### Moji Pomodoro

Pomodoro chạy trên timer monotonic của ESP-IDF, độc lập với luồng audio XiaoZhi:

- Focus: 25 phút.
- Nghỉ ngắn: 5 phút.
- Nghỉ dài: 15 phút sau mỗi 4 phiên Focus hoàn thành.
- Chuyển pha ở chế độ **manual**: khi hết giờ, Moji dừng ở trạng thái chờ xác nhận. Nhấn BOOT hoặc gọi action `confirm` để bắt đầu pha tiếp theo.
- Breathing Coach ở chế độ **suggest**: Moji gợi ý bài thở trong thời gian nghỉ, không tự khởi động.
- Có pause/resume, nhãn công việc tùy chọn và thống kê số phiên hoàn thành trong chu kỳ hiện tại.
- Phiên Pomodoro đang chạy chỉ nằm trong RAM; sau khi khởi động lại, thiết bị trở về trạng thái IDLE, không tự chạy lại một phiên cũ.

Ví dụ bắt đầu một phiên:

```json
{"name":"self.pomodoro.control","arguments":{"action":"start","task":"Viết báo cáo"}}
```

Tạm dừng, tiếp tục hoặc xác nhận chuyển pha:

```json
{"name":"self.pomodoro.control","arguments":{"action":"pause"}}
{"name":"self.pomodoro.control","arguments":{"action":"resume"}}
{"name":"self.pomodoro.control","arguments":{"action":"confirm"}}
```

Xem trạng thái hoặc dừng phiên:

```json
{"name":"self.pomodoro.control","arguments":{"action":"status"}}
{"name":"self.pomodoro.control","arguments":{"action":"stop"}}
```

Khi Pomodoro hoạt động, Smart Break countdown cũ được tạm ngưng để không tạo nhắc nghỉ trùng. Nhắc nước, mắt, vận động và lời nhắc cá nhân vẫn chạy qua Reminder Scheduler.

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
