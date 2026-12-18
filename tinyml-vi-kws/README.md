# Bibot TinyML Vietnamese KWS — Thu Mẫu Không Dây & Huấn Luyện Full-Integer INT8

Bộ công cụ thu thập dữ liệu giọng nói tiếng Việt qua Wi-Fi trực tiếp từ micro **INMP441** trên robot Bibot và huấn luyện mạng **Depthwise-Separable 1D-CNN** lượng tử hóa toàn phần (**Full-Integer INT8**) kèm bộ lọc **Sparse Mel + Window-CMN**, xuất thẳng ra file header C (`kws_model_int8.h`) không cần thư viện ngoài (không phụ thuộc TFLite Micro).

---

## 1. Cấu trúc thư mục

```text
tinyml-vi-kws/
├── dataset/                  # Bộ dữ liệu WAV 16 kHz, 16-bit mono, 1.2 giây/mẫu (thu thực tế từ INMP441)
│   ├── noise/                # Tiếng ồn phòng, quạt, động cơ
│   ├── unknown/              # Lời nói tiếng Việt thông thường ngoài tập lệnh
│   ├── hey_bibot/            # Từ đánh thức "Hey Bibot"
│   ├── tien_len/             # "Tiến lên"
│   ├── lui_lai/              # "Lùi lại"
│   ├── re_trai/              # "Rẽ trái"
│   ├── re_phai/              # "Rẽ phải"
│   └── dung_lai/             # "Dừng lại"
├── export/
│   └── kws_model_int8.h      # Header C tự động sinh (Sparse Mel + Hann + Trọng số & Scales INT8)
├── results/
│   ├── confusion_matrix.png  # Ma trận nhầm lẫn trên tập 20% Blind Test độc lập
│   ├── table_dataset.csv     # Bảng CSV phân chia Train / Val / Blind Test
│   ├── table_dataset.md      # Thống kê Markdown phân chia Train / Val / Blind Test (377 mẫu)
│   ├── table_metrics.csv     # Bảng CSV chỉ số đánh giá chi tiết từng lớp
│   └── table_metrics.md      # Bảng F1, Precision, Recall (Full-INT8 vs Weight-INT8 vs FP32 & 5-Fold CV)
├── record_dataset.py         # Công cụ thu mẫu .wav không dây qua HTTP /capture
├── train_kws.py              # Kịch bản huấn luyện, kiểm định 5-Fold CV & lượng tử hóa Full-INT8
└── requirements.txt          # Thư viện Python cần thiết
```

---

## 2. Cài đặt môi trường Python

```powershell
cd tinyml-vi-kws
python -m venv .venv
.\.venv\Scripts\Activate.ps1
pip install -r requirements.txt
```

---

## 3. Thu thêm mẫu giọng nói không dây (`record_dataset.py`)

Khi mạch ESP32-S3 đang chạy firmware **Offline** (`xiaozhi_offline`), kết nối máy tính vào Wi-Fi `Bibot-OTA` (`192.168.10.1`) hoặc cùng mạng `HappyDuck`:

```powershell
# Xem thống kê số lượng mẫu hiện có của tất cả các lớp:
python record_dataset.py --status

# Thu thêm 15 mẫu cho lớp "dung_lai" (nhấn Enter rồi đọc rõ khi có hiệu lệnh):
python record_dataset.py dung_lai 15 --host 192.168.10.1

# Thu tự động liên tục tiếng ồn nền / tiếng động cơ vào lớp "noise":
python record_dataset.py noise 20 --host 192.168.10.1 --auto
```

---

## 4. Huấn luyện & Xuất mô hình C Header (`train_kws.py`)

```powershell
python train_kws.py
```

### Quy trình đảm bảo tính chặt chẽ khoa học (Zero Data Leakage)
1. **Cách ly tuyệt đối tập kiểm thử mù (`20% Blind Test`):** Tập Blind Test được tách cố định ngay từ đầu (`stratified`), **không bao giờ** tham gia vào bước tăng cường dữ liệu, tính trung bình/độ lệch chuẩn (`feat_mean`/`feat_std`), hiệu chuẩn thang lượng tử hóa (`act_scales`) hay chọn checkpoint (`Val 15%`).
2. **Chuẩn hóa `Window-CMN` (`KWS_USE_WINDOW_CMN = 1`):** Trừ giá trị trung bình vô hướng của toàn cửa sổ Log-Mel `20 × 59`, giúp đặc trưng bất biến với độ lớn âm lượng và khoảng cách micro.
3. **Tăng cường dữ liệu hướng luồng thời gian thực (chỉ trên tập Train):** Co giãn tốc độ nói (`0.88x..1.14x`), dịch thời gian với nền phòng thật, trộn tiếng rít động cơ bước (`250..950 Hz`), và sinh *hard negatives* (xung gõ/va chạm cho `noise`; cắt nửa đầu/nửa cuối từ khóa lệnh cho `unknown`) để chống kích hoạt giả khi trượt cửa sổ `80 ms`.
4. **Kiểm chứng chéo `5-Fold Stratified Cross-Validation`** hoàn toàn trên mô phỏng số nguyên **Full-Integer INT8** khớp bit với mã C trong `kws_engine.c`.

### Kết quả kiểm định mô hình hiện hành (`377` mẫu thu thực tế trên INMP441)
- **Phân bố dữ liệu (`377` mẫu WAV `1.2s`):** `noise` (`80`), `unknown` (`87`), và 6 lớp khẩu lệnh (`hey_bibot`, `tien_len`, `lui_lai`, `re_trai`, `re_phai`, `dung_lai`) mỗi lớp `35` mẫu — tách cố định ~`65% Train` / `15% Val` / `20% Blind Test` (`76` mẫu kiểm thử mù).
- **Độ chính xác 20% Blind Test:** `Full-INT8 = 92.11%` | `Weight-INT8 = 92.11%` | `FP32 = 92.11%` (`Macro-F1 = 0.935`).
- **Kiểm chứng chéo 5-Fold CV (Full-INT8):** `92.83% ± 1.82%` (`Macro-F1 = 0.942 ± 0.013`).
- **Kích thước nhúng:** Trọng số INT8 = **`8,560 B`** | Tổng Flash (Hann + Sparse Mel + Scales + Weights) = **`14,492 B`**.
- Xem bảng chi tiết từng lớp tại [`results/table_metrics.md`](./results/table_metrics.md) và [`results/table_dataset.md`](./results/table_dataset.md).

### Đồng bộ model mới sang 2 dự án Firmware sau khi train lại
Sau khi chạy `train_kws.py`, chép file `export/kws_model_int8.h` sang cả hai bản firmware, kiểm tra mã băm SHA256 đồng nhất rồi chạy `idf.py build`:

```powershell
Copy-Item .\export\kws_model_int8.h ..\xiaozhi_online\main\audio\wake_words\kws_model_int8.h -Force
Copy-Item .\export\kws_model_int8.h ..\xiaozhi_offline\main\kws_model_int8.h -Force
Get-FileHash .\export\kws_model_int8.h, ..\xiaozhi_online\main\audio\wake_words\kws_model_int8.h, ..\xiaozhi_offline\main\kws_model_int8.h
```
