# Bibot Online Firmware — XiaoZhi Cloud AI, MCP Robot Control & TinyML Barge-In

Phiên bản firmware **Online thuần** dành cho module đầu robot **Bibot (ESP32-S3 N16R8)**, phát triển mở rộng trên nền tảng mã nguồn mở XiaoZhi ESP32. Firmware kết hợp trí tuệ nhân tạo đám mây (ASR + LLM + TTS thời gian thực qua MQTT/UDP hoặc WebSocket) với bộ nhận diện từ khóa **TinyML Full-Integer INT8** chạy trực tiếp trên chip và hệ thống điều khiển phần cứng qua **Model Context Protocol (MCP)**.

---

## 1. Các tính năng tùy biến riêng cho Robot Bibot

1. **Đánh thức & Ngắt lời song từ khóa bằng TinyML Full-INT8 (`TinymlWakeWord`):**
   - Thay thế WakeNet mặc định bằng engine **Sparse Mel + Window-CMN + Full-INT8 1D-CNN** (`14.2 KB` Flash) huấn luyện trực tiếp trên micro `INMP441` của Bibot.
   - **Khi chờ (`Idle`):** Nói **`"Hey Bibot"`** (xác nhận 3 cửa sổ trượt = `240 ms`, `conf >= 0.80`, `margin >= 0.40`) để mở kênh hội thoại AI.
   - **Khi robot đang nói (`Speaking` — Dual-Keyword Barge-In, trễ bảo vệ đầu câu `350 ms`, `peak_rms >= 260`):**
     - Nói **`"Hey Bibot"`** (`conf >= 0.85`, `margin >= 0.40`, 3 cửa sổ = `240 ms`) -> Ngắt câu nói hiện tại và chuyển ngay sang trạng thái **Đang nghe (`Listening`)** câu hỏi mới.
     - Nói **`"Dừng lại"`** (`conf >= 0.85`, `margin >= 0.35`, 2 cửa sổ = `160 ms`) -> Ngắt lời ngay lập tức, đóng phiên âm thanh và đưa robot về trạng thái **Chờ (`Idle`)** (ghi log đo độ trễ `[NCKH_BARGE_IN]`).
2. **Bộ lọc khử lệch DC 32-bit cho micro INMP441 (`NoAudioCodec::Read`):**
   - Lọc thông cao 1 cực trực tiếp trên mẫu I2S 32-bit trước khi dịch xuống 16-bit PCM, kết hợp điện trở kéo xuống (`gpio_pulldown_en`) trên `GPIO 9`, loại bỏ hoàn toàn hiện tượng bão hòa cắt ngọn do thành phần DC `~23016` của INMP441.
3. **Điều khiển xe 2 bánh qua Wi-Fi HTTP & MCP (`CarController` — 8 công cụ MCP):**
   - Cung cấp các công cụ MCP cho LLM tự động gọi khi người dùng ra lệnh bằng ngôn ngữ tự nhiên:
     - `self.car.move_forward(rpm, seconds)`
     - `self.car.move_backward(rpm, seconds)`
     - `self.car.turn_left(rpm, seconds)`
     - `self.car.turn_right(rpm, seconds)`
     - `self.car.stop(emergency)`
     - `self.car.set_ip(ip)`, `self.car.calibrate(spr, acc, drive_rpm, turn_rpm)`, `self.car.get_status()`
   - Tương thích mạch **Arduino UNO R4 WiFi (`HappyDuck Tier-1`)**: mặc định `IP = 10.0.37.100`, `spr = 1600`, gia tốc `acc = 3200 steps/s²`, `drive_rpm = 90` (tối đa `300`), `turn_rpm = 70` (tối đa `240`), đảo chiều từng bánh `inv1 = 0`, `inv2 = 0`, nhịp **Keep-Alive `250 ms` (`4 Hz`)** (toàn bộ đều chỉnh trực tiếp được trên Web `:8080` và lưu NVS) để xe chạy mượt liên tục các lệnh dài (3–15 giây) không bị giật hay cắt sớm bởi watchdog của Arduino.
4. **Điều khiển cổ xoay động cơ bước TMC2209 (`NeckController` — 6 công cụ MCP):**
   - Phát xung phần cứng chính xác bằng `gptimer` ISR (ghi trực tiếp thanh ghi GPIO, xung `STEP = 5 µs`) với đường cong vận tốc S-curve số nguyên mượt mà trên `GPIO 10 (EN)`, `GPIO 11 (STEP)`, `GPIO 12 (DIR)`.
   - Mặc định vi bước `1/16` (`3200` bước/vòng), `speed_us = 600`, giới hạn góc an toàn `[-170°, +170°]`, tự động nhả dòng giữ (`NECK_HOLD_TORQUE = false`, `EN = HIGH`) sau khi xoay xong để tiết kiệm pin và chống nóng.
   - Công cụ MCP: `self.neck.turn(angle)`, `self.neck.look_at(angle)`, `self.neck.center()`, `self.neck.shake_head()`, `self.neck.calibrate(steps_per_rev, shake_angle, speed_us)`, `self.neck.get_status()`.
5. **Trang Web cấu hình trực quan & Nạp OTA nội bộ (` cổng :8080 `):**
   - Truy cập `http://<IP_BIBOT>:8080/` để đổi IP Arduino R4, tinh chỉnh `Steps/vòng (spr)`, `Gia tốc (acc)`, `Drive RPM`, `Turn RPM`, đảo dấu từng bánh `r1`/`r2` (`inv1`/`inv2`), vi bước/tốc độ cổ, bấm nút test trực tiếp từng động cơ và **nạp cập nhật `xiaozhi.bin` qua Wi-Fi LAN** mà không cần tháo vỏ cắm dây USB.
   - Đã khóa tự động Cloud Auto-OTA và đánh dấu `MarkCurrentVersionValid()` ngay khi khởi động để bảo vệ firmware tùy biến không bao giờ bị ghi đè hoặc rollback khi mất Internet.
   - Giới hạn công suất phát Wi-Fi mặc định `14 dBm` (`max_tx_power = 56`) giúp ngăn sụt áp Brownout khi phát loa đồng thời với truyền Wi-Fi.

---

## 2. Cấu hình mặc định & Các tệp mã nguồn tùy biến chính

Các thiết lập chuẩn của Bibot đã được lưu sẵn trong [`sdkconfig.defaults`](./sdkconfig.defaults) và [`sdkconfig.defaults.esp32s3`](./sdkconfig.defaults.esp32s3):
- Bo mạch: `CONFIG_BOARD_TYPE_BREAD_COMPACT_WIFI_LCD=y`
- Màn hình: `CONFIG_LCD_ST7789_240X240=y` (đã căn chỉnh xoay 180° tại [`main/boards/bread-compact-wifi-lcd/config.h`](./main/boards/bread-compact-wifi-lcd/config.h))
- Ngôn ngữ giao diện: `CONFIG_LANGUAGE_VI_VN=y`
- Bảng phân vùng 16 MB Flash: `partitions/v2/16m.csv` + 8 MB Octal PSRAM (`80 MHz`).

### Bản đồ các tệp đã tùy biến từ XiaoZhi gốc
| Tệp mã nguồn | Nội dung tùy biến cho Bibot |
|---|---|
| [`main/audio/wake_words/tinyml_wake_word.h`](./main/audio/wake_words/tinyml_wake_word.h) & [`.cc`](./main/audio/wake_words/tinyml_wake_word.cc) | Đánh thức `"Hey Bibot"` & Dual-Keyword Speaking Barge-In (`"Hey Bibot"` / `"Dừng lại"`) |
| [`main/audio/wake_words/kws_engine.h`](./main/audio/wake_words/kws_engine.h) & [`.c`](./main/audio/wake_words/kws_engine.c) | Lõi suy luận C thuần Sparse Mel + Window-CMN + Full-INT8 1D-CNN (dùng chung với bản Offline) |
| [`main/audio/wake_words/kws_model_int8.h`](./main/audio/wake_words/kws_model_int8.h) | Trọng số & thang lượng tử hóa INT8 (`14,492 B` Flash) xuất từ `tinyml-vi-kws` |
| [`main/audio/codecs/no_audio_codec.cc`](./main/audio/codecs/no_audio_codec.cc) | Bộ lọc khử lệch DC 32-bit I2S & kéo xuống `GPIO_PULLDOWN` cho micro INMP441 (`GPIO 9`) |
| [`main/boards/bread-compact-wifi-lcd/car_controller.h`](./main/boards/bread-compact-wifi-lcd/car_controller.h) | 8 công cụ MCP điều khiển xe qua HTTP + Keep-Alive `900 ms` + Web UI & LAN OTA cổng `:8080` |
| [`main/boards/bread-compact-wifi-lcd/neck_controller.h`](./main/boards/bread-compact-wifi-lcd/neck_controller.h) | 6 công cụ MCP điều khiển cổ TMC2209 bằng `gptimer` ISR + quỹ đạo S-curve số nguyên |
| [`main/boards/bread-compact-wifi-lcd/compact_wifi_board_lcd.cc`](./main/boards/bread-compact-wifi-lcd/compact_wifi_board_lcd.cc) | Khởi tạo `CarController`, `NeckController` & giới hạn `max_tx_power = 56` (`14 dBm`) |
| [`main/application.cc`](./main/application.cc) | Xử lý ngắt lời `[NCKH_BARGE_IN]`, khóa Cloud Auto-OTA & `MarkCurrentVersionValid()` cho LAN OTA |

---

## 3. Hướng dẫn Biên dịch & Nạp Firmware

### Bước 1: Biên dịch với ESP-IDF v5.5.6
```powershell
cd xiaozhi_online
idf.py set-target esp32s3
idf.py build
```
File nhị phân đầu ra: `build/xiaozhi.bin` (`~2.60 MB`).

### Bước 2: Nạp qua cáp USB (lần đầu hoặc khi chuyển từ bản Offline sang)
Chạy file tự động (truyền cổng COM tương ứng, ví dụ `COM8`; lưu ý `flash_bibot.bat` mặc định gọi ESP-IDF tại `C:\Espressif\frameworks\esp-idf-v5.5.6`):
```powershell
.\flash_bibot.bat COM8
```
Hoặc dùng lệnh chuẩn trong môi trường ESP-IDF 5.5 bất kỳ:
```powershell
idf.py -p COM8 flash
```

### Bước 3: Cập nhật nhanh qua Wi-Fi OTA (cho các lần sửa code Online tiếp theo)
Khi Bibot đã kết nối Wi-Fi cùng mạng với máy tính (xem IP trên màn hình LCD hoặc router):
```powershell
powershell -ExecutionPolicy Bypass -File .\ota_upload.ps1 -HostIp <IP_CUA_BIBOT>
```

---

## 4. Kết nối Wi-Fi & Sử dụng

1. **Cấu hình Wi-Fi cho Bibot:**
   - Nếu chưa có Wi-Fi đã lưu (hoặc nhấn nút `BOOT` trong lúc khởi động đang quét mạng), Bibot sẽ phát điểm truy cập cấu hình Wi-Fi. Dùng điện thoại/máy tính kết nối vào AP của Bibot và nhập SSID/mật khẩu mạng (ví dụ `HappyDuck`).
2. **Kiểm tra kết nối với Arduino UNO R4:**
   - Mở trình duyệt tới `http://<IP_CUA_BIBOT>:8080/`, điền đúng IP của mạch Arduino R4 (mặc định `10.0.37.100`), nhấn **Lưu cấu hình** rồi bấm **Ping R4** / **Tiến lên** / **Lắc đầu** để kiểm tra phần cứng.
   - *Mẹo nếu dùng USB 4G phát Wi-Fi (như Olax):* Đảm bảo đặt SSID ở mục **Main SSID** (tắt Guest SSID / AP Isolation) để ESP32-S3 và Arduino UNO R4 nhìn thấy nhau trong mạng LAN.
3. **Ra lệnh giọng nói:**
   - Gọi **`"Hey Bibot"`** -> chờ tiếng *Bíp* và biểu tượng **Đang nghe** -> nói tự nhiên bằng tiếng Việt, ví dụ:
     - *"Đi thẳng về phía trước 5 giây"*
     - *"Lùi lại một chút"*
     - *"Quay xe sang trái"*
     - *"Quay đầu nhìn sang phải 90 độ"* / *"Lắc đầu đi"*
     - *"Dừng xe lại ngay"*
