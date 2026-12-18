# Bibot Educational Mobile Robot — Hệ Thống Điều Khiển Giọng Nói AI (Online Cloud + Offline TinyML)

Dự án phần mềm nhúng và học máy trên vi điều khiển (**TinyML**) cho robot di động giáo dục **Bibot**, sử dụng module trung tâm **ESP32-S3 N16R8** (16 MB Flash, 8 MB Octal PSRAM) điều khiển cổ xoay bước **TMC2209** (1 bậc tự do) và giao tiếp qua mạng Wi-Fi LAN HTTP REST với mạch điều khiển hai bánh xe **Arduino UNO R4 WiFi (`HappyDuck Tier-1`)**.

---

## 1. Cấu trúc kho mã nguồn (Repository Structure)

Dự án được tách thành **3 phân hệ độc lập, rõ ràng**:

```text
Xiaozhi/
├── xiaozhi_online/               # [Mode 1 - Firmware Online] XiaoZhi Cloud AI + MCP + TinyML Wake/Barge-In
├── xiaozhi_offline/              # [Mode 2 - Firmware Offline] Điều khiển giọng nói tiếng Việt 100% cục bộ
├── tinyml-vi-kws/                # Bộ thu âm không dây & huấn luyện mô hình TinyML Full-Integer INT8 KWS
├── .gitignore                    # Loại bỏ build/, managed_components/, .venv/, backups/, *.exe khi đẩy Git
└── README.md                     # Tài liệu tổng quan & hướng dẫn vận hành toàn hệ thống
```

| Phân hệ | Vai trò chính | Đầu ra biên dịch / xuất file |
|---|---|---|
| [`xiaozhi_online`](./xiaozhi_online/README.md) | Trò chuyện hội thoại AI tiếng Việt hai chiều (ASR -> LLM -> TTS), điều khiển xe & cổ qua **14 công cụ MCP** (`8` xe + `6` cổ), đánh thức ngoại tuyến `"Hey Bibot"` & ngắt lời thông minh (**Dual-Keyword Barge-In**: `"Hey Bibot"` / `"Dừng lại"`), cấu hình Web `:8080` & nạp OTA LAN | `build/xiaozhi.bin` (`0x299b20 B` ~ `2.60 MB`, trống `34%`) |
| [`xiaozhi_offline`](./xiaozhi_offline/README.md) | Nhận diện từ khóa tiếng Việt 24/7 trên biên (**Full-INT8 1D-CNN**) không cần Internet, hiển thị biểu cảm khuôn mặt trên LCD ST7789, phát **8 đoạn phản hồi tiếng Việt PCM**, thu mẫu `/capture` & nạp OTA qua Web `:80` | `build/xiaozhi_offline.bin` (`0x167780 B` ~ `1.40 MB`, trống `53%`) |
| [`tinyml-vi-kws`](./tinyml-vi-kws/README.md) | Công cụ thu dữ liệu `.wav` trực tiếp từ micro INMP441 qua Wi-Fi (`record_dataset.py`) và huấn luyện mô hình 1D-CNN lượng tử hóa toàn phần **Full-Integer INT8** kèm chuẩn hóa **Window-CMN** (`train_kws.py`) | `export/kws_model_int8.h` (`14,492 B` Flash) |

---

## 2. Sơ đồ kiến trúc hệ thống (System Architecture)

```mermaid
flowchart LR
    MIC["Micro I2S INMP441 (16 kHz, 32-bit DC Blocker)"] --> MODE{"Phiên bản Firmware nạp"}

    subgraph ONLINE ["Mode 1: Firmware Online (xiaozhi_online)"]
        W_DET["TinyML Full-INT8 Wake & Barge-In ('Hey Bibot' / 'Dừng lại')"]
        CLOUD["XiaoZhi AI Server (Opus <-> ASR / LLM / TTS)"]
        MCP["MCP Server trên ESP32-S3 (14 tools: 8 self.car.* & 6 self.neck.*)"]
        WEB_ON["Web Config & LAN OTA (:8080)"]
        W_DET -->|"Đánh thức / Ngắt lời"| CLOUD
        CLOUD -->|"Gọi công cụ MCP"| MCP
    end

    subgraph OFFLINE ["Mode 2: Firmware Offline (xiaozhi_offline)"]
        KWS["Core 1: Sparse Mel + Window-CMN + Full-INT8 1D-CNN"]
        GATE["Bộ giải mã cửa sổ trượt (RMS Gate + Active Frames + Margin + Multi-Window)"]
        ACT_OFF["Core 0: Phát 8 PCM tiếng Việt + Biểu cảm mắt ST7789"]
        WEB_OFF["Web Live Log, /capture & OTA (:80)"]
        KWS --> GATE --> ACT_OFF
    end

    MODE -->|"Online"| W_DET
    MODE -->|"Offline"| KWS

    MCP --> NECK["Động cơ bước cổ TMC2209 (GPIO 10/11/12, 1/16 = 3200 bước/vòng)"]
    MCP -->|"HTTP GET /set + Keep-Alive 250 ms"| R4["Arduino UNO R4 WiFi (HappyDuck Tier-1, 10.0.37.100)"]
    ACT_OFF --> NECK
    ACT_OFF -->|"HTTP GET /set + Keep-Alive 250 ms"| R4
```

---

## 3. Sơ đồ đấu nối phần cứng (Hardware Pinout — ESP32-S3 N16R8)

Cả hai bản firmware **Online** và **Offline** dùng chung **100% sơ đồ chân phần cứng**:

| Cụm linh kiện | Tín hiệu | Chân ESP32-S3 | Ghi chú kỹ thuật |
|---|---|:---:|---|
| **Micro số INMP441** | `WS` / `SCK` / `SD` | `GPIO 14` / `13` / `9` | I2S chuẩn Philips 16 kHz, 32-bit -> lọc DC 1 cực -> 16-bit PCM (`L/R` nối `GND`) |
| **Khuếch đại loa MAX98357A** | `DOUT` / `BCLK` / `LRCK` | `GPIO 7` / `15` / `16` | I2S Simplex độc lập với kênh Micro |
| **Màn hình IPS ST7789 240×240** | `CLK` / `MOSI` / `RST` / `DC` / `CS` | `GPIO 4` / `5` / `6` / `17` / `18` | SPI3, xoay 180° (`MIRROR_X=true`, `MIRROR_Y=true`, `OFFSET_Y=80`) |
| **Driver cổ xoay TMC2209** | `EN` / `STEP` / `DIR` | `GPIO 10` / `11` / `12` | Vi bước `1/16` (`3200` bước/vòng), tự nhả `EN=HIGH` khi đứng yên để tiết kiệm dòng |
| **Nút nhấn & LED** | `BOOT` / `LED` | `GPIO 0` / `GPIO 48` | Nhấn `BOOT` để bật/tắt hội thoại hoặc vào cấu hình Wi-Fi |

### Giao thức HTTP điều khiển xe (ESP32-S3 -> Arduino UNO R4 WiFi)
- **Mạng Wi-Fi LAN mặc định:** SSID `HappyDuck` (IP Arduino mặc định: `10.0.37.100`, có thể đổi trực tiếp trên Web UI `:8080` hoặc qua giọng nói AI ở bản Online).
- **Lệnh chạy động cơ:** `GET http://<ARDUINO_IP>/set?spr=1600&acc=3200&r1=<rpm_trai>&r2=<rpm_phai>`
  - `acc = 3200` (`steps/s²`, tương thích firmware `HappyDuck Tier-1`).
  - `CAR_INVERT_MOTOR_1 = false`, `CAR_INVERT_MOTOR_2 = false` (hai bánh cắm cùng chiều dây: tiến `r1=+90, r2=+90`; lùi `r1=-90, r2=-90`; rẽ `+70/-70` và `-70/+70`; ở bản Online có thể chỉnh trực tiếp `spr`, `acc`, `RPM` và đảo dấu từng bánh `inv1`/`inv2` ngay trên Web `:8080`).
  - **Cơ chế Keep-Alive `250 ms` (`4 Hz`):** Khi xe chạy liên tục nhiều giây (ví dụ 3–15 giây), ESP32-S3 tự động gửi lặp gói `/set` mỗi `250 ms` (cùng nhịp với Layer 2/3, có thể chỉnh `0..2000 ms` trên Web `:8080`) để giữ watchdog an toàn trên Arduino UNO R4 luôn thông suốt, tránh hiện tượng xe đi giật từng khúc, và gửi `/stop` chính xác khi hết thời gian.
- **Lệnh dừng / phanh khẩn cấp:** `GET /stop` hoặc `GET /estop` (tự động xóa sạch hàng đợi lệnh cũ để ưu tiên dừng tức thì).

---

## 4. Điểm nổi bật của Mô hình TinyML Tiếng Việt (`tinyml-vi-kws`)

- **Kiến trúc siêu nhẹ:** Depthwise-Separable 1D-CNN lượng tử hóa toàn phần **Full-Integer INT8** (`int8_t` trọng số × `int8_t` kích hoạt -> tích lũy `int32_t`) kết hợp bảng **Sparse Mel Filterbank** (20 băng Mel × 59 khung = 1.18 giây).
- **Dung lượng bộ nhớ cực nhỏ:** Chỉ **`8,560 bytes`** trọng số INT8 (tổng toàn bộ bảng Hann + Sparse Mel + Scales + Weights = **`14,492 bytes`** ~ `14.2 KB` Flash), thời gian suy luận ~`2–4 ms` trên ESP32-S3.
- **Chuẩn hóa `Window-CMN` (Per-Window Scalar Mean Normalization):** Triệt tiêu sự phụ thuộc vào khoảng cách nói (từ 20 cm đến >1.5 m) và khử hiện tượng học vẹt theo độ lớn phiên thu âm.
- **Chống kích hoạt giả nhiều tầng:**
  1. Bộ lọc khử lệch DC 32-bit trước khi dịch bit (`NoAudioCodec::Read` & `voice_sr_task`) giúp không bao giờ bị cắt ngọn sóng dương ở `+32767`.
  2. Cổng năng lượng `peak_rms` (`180` cho câu lệnh, `240` cho `"Hey Bibot"`, `260` khi Barge-In) + đếm số khung có tiếng nói `active_frames >= 10` (`>= 200 ms`) loại bỏ hoàn toàn tiếng gõ bàn, ho, va chạm ngắn.
  3. Kiểm tra biên độ tin cậy `margin = p_best - p_second` (`>= 0.40` cho từ đánh thức, `>= 0.35` cho câu lệnh), tổng xác suất lớp nền `p_noise + p_unknown <= 0.20`, và xác nhận liên tiếp **3 cửa sổ (`240 ms`)** cho `"Hey Bibot"` / **2 cửa sổ (`160 ms`)** cho mọi lệnh điều khiển.
- **Kết quả kiểm định độc lập (trên 377 mẫu thu thực tế từ INMP441):**
  - **20% Blind Test (Full-INT8):** Độ chính xác **`92.11%`** (`Macro-F1 = 0.935`), khớp 100% với mô hình `FP32`.
  - **5-Fold Stratified Cross-Validation (Full-INT8):** **`92.83% ± 1.82%`** (`Macro-F1 = 0.942 ± 0.013`).

---

## 5. Hướng dẫn Biên dịch & Nạp mạch (ESP-IDF v5.5.6)

### Yêu cầu môi trường
- **ESP-IDF:** Phiên bản **v5.5.x** (khuyến nghị `v5.5.6` trên Windows/Linux/macOS).
- **Python (cho `tinyml-vi-kws`):** Python 3.10+ kèm `pip install -r tinyml-vi-kws/requirements.txt`.

### A. Biên dịch & Nạp Bản Online (`xiaozhi_online`)
```powershell
# Mở ESP-IDF 5.5 PowerShell / CMD:
cd xiaozhi_online
idf.py set-target esp32s3
idf.py build

# Nạp lần đầu qua cáp USB (hoặc chạy trực tiếp flash_bibot.bat COM8):
idf.py -p COM8 flash
```
- **Nạp nhanh không dây qua Wi-Fi LAN OTA** (khi mạch đang chạy Bản Online trong cùng mạng Wi-Fi):
  ```powershell
  powershell -ExecutionPolicy Bypass -File .\ota_upload.ps1 -HostIp <IP_CUA_BIBOT>
  ```
  Hoặc mở trình duyệt vào `http://<IP_CUA_BIBOT>:8080/` để cấu hình IP Arduino, tốc độ xe, vi bước cổ và upload file `build/xiaozhi.bin`.

### B. Biên dịch & Nạp Bản Offline (`xiaozhi_offline`)
```powershell
# Mở ESP-IDF 5.5 PowerShell / CMD:
cd xiaozhi_offline
idf.py set-target esp32s3
idf.py build

# Nạp lần đầu qua cáp USB (hoặc chạy flash_bibot_offline.bat COM8):
idf.py -p COM8 flash
```
- **Nạp nhanh không dây qua Wi-Fi OTA** (khi mạch đang chạy Bản Offline — kết nối Wi-Fi `Bibot-OTA` mật khẩu `12345678` hoặc cùng mạng `HappyDuck`):
  ```powershell
  powershell -ExecutionPolicy Bypass -File .\ota_upload.ps1 -HostIp 192.168.10.1
  ```

> [!WARNING]
> **Lưu ý bắt buộc khi chuyển đổi qua lại giữa Bản Online và Bản Offline:**
> - **Bản Online** dùng bảng phân vùng `partitions/v2/16m.csv` (`ota_data` tại `0xd000`, phân vùng `app` `0x3f0000`, `assets` tại `0x800000`).
> - **Bản Offline** dùng bảng phân vùng `partitions.csv` (`ota_data` tại `0xf000`, phân vùng `app` `0x300000`).
> - Vì hai bảng phân vùng khác nhau, **khi chuyển từ Online sang Offline (hoặc từ Offline sang Online), BẮT BUỘC phải nạp qua cáp USB (`idf.py -p COMx flash`)** để ghi lại đúng bảng phân vùng. Chỉ sử dụng Wi-Fi OTA khi cập nhật phiên bản mới trong **cùng một dòng** (Online -> Online hoặc Offline -> Offline).

---

## 6. Checklist kiểm tra trước khi đẩy lên Git (`git push`)

1. **Kiểm tra thông tin Wi-Fi trong bản Offline:**
   - Mở [`xiaozhi_offline/main/main.c`](./xiaozhi_offline/main/main.c) (dòng `61–63`): hiện đang đặt `CAR_WIFI_SSID = "HappyDuck"`, `CAR_WIFI_PASS = "1231231231"`, `CAR_HTTP_HOST = "10.0.37.100"` cho mạng nội bộ của robot. Nếu đẩy lên **Public GitHub**, bạn có thể giữ nguyên nếu đây chỉ là mật khẩu hotspot cục bộ của xe, hoặc đổi thành `"YOUR_WIFI_SSID"` / `"YOUR_WIFI_PASS"` nếu muốn ẩn. (Bản Online lưu Wi-Fi trong NVS riêng nên **không chứa bất kỳ mật khẩu Wi-Fi nào trong mã nguồn**).
2. **Dọn thư mục cũ & kiểm tra `.gitignore`:**
   - Nếu trên máy vẫn còn thư mục cũ `xiaozhi-esp32-share-main/` (bị Windows giữ khóa khi đang mở trong IDE/Explorer), hãy đóng cửa sổ đang mở nó rồi xóa đi cho gọn thư mục.
   - File [`.gitignore`](./.gitignore) ở thư mục gốc đã chặn sẵn `xiaozhi-esp32-share-main/`, `backups/`, `*.exe` (bộ cài ESP-IDF > 1.5 GB), `**/build/`, `**/managed_components/`, `**/.venv/`, `**/sdkconfig`, `**/dependencies.lock` và các thư mục thử nghiệm lẻ (`fusion-bridge/`, `hey-bot-lab/`, `paper-scripts/`, `xiaozhi-neck-c3/`).
   - Trước khi commit, luôn chạy `git status` để chắc chắn chỉ có 3 thư mục chuẩn (`xiaozhi_online/`, `xiaozhi_offline/`, `tinyml-vi-kws/`), `.gitignore` và `README.md` được đưa vào staging.
3. **Các câu lệnh Git gợi ý:**
   ```powershell
   cd C:\HocTap_DaiHoc\02_DoAn_KinhNghiem\Lab_NghienCuu\Xiaozhi
   git init
   git status
   git add .
   git commit -m "feat: add Bibot Online MCP firmware, Offline TinyML voice car firmware, and Window-CMN INT8 KWS trainer"
   ```
