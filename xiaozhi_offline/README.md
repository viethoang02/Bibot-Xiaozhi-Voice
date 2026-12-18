# Bibot Offline Firmware — Điều Khiển Xe & Cổ Robot Bằng Giọng Nói Tiếng Việt 100% Cục Bộ

Firmware **Offline độc lập** cho robot **Bibot (ESP32-S3 N16R8)**, thực hiện toàn bộ quy trình thu âm I2S, trích xuất phổ **Sparse Log-Mel + Window-CMN**, suy luận mạng nơ-ron **Full-Integer INT8 1D-CNN**, vẽ biểu cảm khuôn mặt lên màn hình **ST7789 240×240**, phát giọng phản hồi tiếng Việt PCM qua loa **MAX98357A**, xoay cổ **TMC2209** và gửi lệnh điều khiển bánh xe qua Wi-Fi LAN HTTP tới **Arduino UNO R4 WiFi** mà **không cần kết nối Internet hay máy chủ đám mây**.

---

## 1. Cấu trúc thư mục & Danh sách khẩu lệnh hỗ trợ

```text
xiaozhi_offline/
├── main/
│   ├── main.c                    # Toàn bộ luồng thu âm, KWS, LCD biểu cảm, HTTP xe, cổ TMC2209 & Web/OTA :80
│   ├── kws_engine.h / .c         # Lõi suy luận C thuần Sparse Mel + Window-CMN + Full-INT8 1D-CNN
│   ├── kws_model_int8.h          # Trọng số & thang lượng tử hóa INT8 (14,492 B Flash, đồng bộ với bản Online)
│   └── sounds/                   # 8 đoạn giọng nói tiếng Việt PCM (16 kHz, 16-bit mono) nhúng thẳng vào Flash
│       ├── wake.pcm, ready.pcm, forward.pcm, backward.pcm
│       └── left.pcm, right.pcm, stop.pcm, shake.pcm
├── partitions.csv                # Bảng phân vùng 16 MB Flash hỗ trợ Dual-OTA (app 0x300000)
├── sdkconfig.defaults            # Thiết lập mặc định cho ESP32-S3 N16R8 (16 MB Flash, 8 MB Octal PSRAM)
├── flash_bibot_offline.bat       # Kịch bản nạp nhanh qua cổng USB COM
└── ota_upload.ps1                # Kịch bản nạp nhanh không dây qua Wi-Fi OTA
```

Mô hình TinyML hiện hành ([`main/kws_model_int8.h`](./main/kws_model_int8.h)) phân loại 8 lớp âm thanh thời gian thực mỗi `80 ms`:

| Khẩu lệnh đọc | Nhãn lớp KWS | Yêu cầu xác nhận | Hành động thực thi |
|---|---|:---:|---|
| **"Hey Bibot"** | `hey_bibot` | 3 cửa sổ (`240 ms`), `conf >= 0.80`, `margin >= 0.40`, `peak_rms >= 240` | Đánh thức robot trong **8 giây** (`VOICE_STATE_AWAKE`), mắt sáng lắng nghe, phát âm báo `wake.pcm` |
| **"Tiến lên"** | `tien_len` | 2 cửa sổ (`160 ms`), `conf >= 0.78`, `margin >= 0.35`, `peak_rms >= 180` | Bánh xe tiến thẳng `90 RPM` trong `3.0 giây` (keep-alive `250 ms`) + mắt cười + phát `forward.pcm` |
| **"Lùi lại"** | `lui_lai` | 2 cửa sổ (`160 ms`), `conf >= 0.78`, `margin >= 0.35`, `peak_rms >= 180` | Bánh xe chạy lùi `90 RPM` trong `3.0 giây` (keep-alive `250 ms`) + mắt ngạc nhiên + phát `backward.pcm` |
| **"Rẽ trái"** | `re_trai` | 2 cửa sổ (`160 ms`), `conf >= 0.78`, `margin >= 0.35`, `peak_rms >= 180` | Xoay xe sang trái `70 RPM` trong `1.5 giây` + mắt liếc trái + phát `left.pcm` |
| **"Rẽ phải"** | `re_phai` | 2 cửa sổ (`160 ms`), `conf >= 0.78`, `margin >= 0.35`, `peak_rms >= 180` | Xoay xe sang phải `70 RPM` trong `1.5 giây` + mắt liếc phải + phát `right.pcm` |
| **"Dừng lại"** | `dung_lai` | 2 cửa sổ (`160 ms`), `conf >= 0.76`, `margin >= 0.35`, `peak_rms >= 180` | Xóa sạch hàng đợi lệnh cũ (`xQueueReset`), gửi `/stop` dừng ngay + phát `stop.pcm` *(hoạt động cả khi đang `SLEEP` nếu xe đang chạy)* |
| *(Tiếng ồn / Rít motor)* | `noise` | Tự động chặn (`p_noise + p_unknown <= 0.20`) | Bỏ qua an toàn |
| *(Lời nói khác lệnh)* | `unknown` | Tự động chặn (`p_noise + p_unknown <= 0.20`) | Bỏ qua an toàn |

- **Ra chuỗi lệnh liên tiếp:** Mỗi khẩu lệnh hợp lệ trong trạng thái `AWAKE` sẽ **tự động gia hạn cửa sổ nghe thêm `8 giây`** (kèm khóa chống lặp `1000 ms` cho các lệnh di chuyển; riêng `"Dừng lại"` luôn thực thi tức thì không bị chặn bởi cooldown).
- *(Mã nguồn [`main/main.c`](./main/main.c) cũng hỗ trợ sẵn các nhánh điều khiển cổ `lac_dau`, `nhin_trai`, `nhin_phai` ngay khi bạn thu thêm mẫu và huấn luyện mở rộng lên 11 lớp bằng `tinyml-vi-kws`).*

---

## 2. Cấu hình Mạng & Động cơ trong `main/main.c`

Trước khi biên dịch, kiểm tra các hằng số ở đầu file [`main/main.c`](./main/main.c) (dòng `61–122`):

```c
#define CAR_WIFI_SSID       "HappyDuck"     // Tên Wi-Fi nội bộ kết nối chung với Arduino UNO R4
#define CAR_WIFI_PASS       "1231231231"    // Mật khẩu Wi-Fi nội bộ
#define CAR_HTTP_HOST       "10.0.37.100"   // Địa chỉ IP của Arduino UNO R4 WiFi

#define OTA_AP_SSID         "Bibot-OTA"     // Điểm phát Wi-Fi riêng của ESP32-S3 để xem Log / nạp OTA / thu âm
#define OTA_AP_PASS         "12345678"
#define OTA_AP_IP_STR       "192.168.10.1"

#define CAR_SPR             1600            // Bước/vòng của bánh xe
#define CAR_ACC             3200            // Gia tốc steps/s^2 (khớp Arduino HappyDuck Tier-1)
#define CAR_DRIVE_RPM       90              // Tốc độ tiến / lùi
#define CAR_TURN_RPM        70              // Tốc độ rẽ trái / phải
#define NECK_STEPS_PER_REV  3200            // Vi bước 1/16 trên TMC2209 = 3200 bước/vòng
```

> [!NOTE]
> Nếu đưa mã nguồn lên kho Git công khai (Public Repository), hãy kiểm tra hoặc thay `CAR_WIFI_SSID` / `CAR_WIFI_PASS` nếu bạn không muốn công khai mật khẩu hotspot cục bộ của nhóm.

---

## 3. Biên dịch & Nạp Firmware

### Bước 1: Biên dịch với ESP-IDF v5.5.6
```powershell
cd xiaozhi_offline
idf.py set-target esp32s3
idf.py build
```
File nhị phân đầu ra: `build/xiaozhi_offline.bin` (`~1.40 MB`).

### Bước 2: Nạp lần đầu qua cáp USB (hoặc khi chuyển từ bản Online sang)
(`flash_bibot_offline.bat` mặc định gọi ESP-IDF tại `C:\Espressif\frameworks\esp-idf-v5.5.6`):
```powershell
.\flash_bibot_offline.bat COM8
```
Hoặc trong môi trường ESP-IDF 5.5 bất kỳ:
```powershell
idf.py -p COM8 flash
```

### Bước 3: Nạp không dây qua Wi-Fi OTA & Xem Live Log
ESP32-S3 chạy đồng thời chế độ **AP + STA**:
1. Kết nối máy tính vào Wi-Fi **`Bibot-OTA`** (mật khẩu `12345678`) -> truy cập `http://192.168.10.1/`, **HOẶC** kết nối chung mạng **`HappyDuck`** -> truy cập `http://<IP_STA_CUA_BIBOT>/`.
2. Trên giao diện Web, bạn có thể:
   - Theo dõi **Live Log** thời gian thực (bao gồm mức `RMS` micro, trạng thái `SLEEP`/`AWAKE`, log ứng viên `[KWS_CAND]` và kết quả gửi HTTP tới UNO R4).
   - Bấm **Chẩn đoán Mic** để tự động kiểm tra kênh I2S `LEFT`/`RIGHT` của INMP441.
   - Chọn file `build/xiaozhi_offline.bin` để **Upload & Flash OTA**, hoặc chạy lệnh từ PowerShell:
     ```powershell
     powershell -ExecutionPolicy Bypass -File .\ota_upload.ps1 -HostIp 192.168.10.1
     ```
   - Các HTTP endpoint phục vụ giám sát & nghiên cứu trên cổng `:80`: `/` (giao diện điều khiển), `/status` (JSON trạng thái), `/log` (log văn bản), `/reconnect` (kết nối lại Wi-Fi STA), `/micdiag` (kiểm tra micro I2S), `/ota` (nạp firmware POST binary), và `GET /capture?ms=1200` (trả về trực tiếp file `16 kHz 16-bit mono WAV` từ micro INMP441 để thu mẫu huấn luyện với [`tinyml-vi-kws`](../tinyml-vi-kws/README.md)).
