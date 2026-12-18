# Bộ Công cụ Chuyển đổi và Phát Âm thanh Định dạng P3

Thư mục này chứa các công cụ Python để xử lý các tệp âm thanh định dạng P3 dành riêng cho XiaoZhi:

## 1. Công cụ Chuyển đổi Âm thanh sang P3 (`convert_audio_to_p3.py`)

Chuyển đổi các tệp âm thanh thông thường (MP3, WAV...) sang định dạng luồng P3 (4-byte header + gói tin nén Opus) đồng thời chuẩn hóa âm lượng (Loudness normalization).

### Cách sử dụng

```bash
python convert_audio_to_p3.py <file_am_thanh_vao> <file_p3_dau_ra> [-l LUFS] [-d]
```

Trong đó:
- `-l`: Chỉ định mức âm lượng mục tiêu (mặc định -16 LUFS).
- `-d`: Vô hiệu hóa chuẩn hóa âm lượng.

## 2. Công cụ Phát Âm thanh P3 (`play_p3.py`)

Giải mã và phát trực tiếp các tệp âm thanh định dạng P3 trên máy tính.

```bash
python play_p3.py output.p3
```

## 3. Công cụ Giao diện Đồ họa Chuyển đổi Hàng loạt (`batch_convert_gui.py`)

Cung cấp giao diện GUI trực quan để chuyển đổi âm thanh hàng loạt qua lại giữa MP3/WAV và P3.

```bash
python batch_convert_gui.py
```

## Cài đặt Thư viện Phụ thuộc

```bash
pip install -r requirements.txt
```