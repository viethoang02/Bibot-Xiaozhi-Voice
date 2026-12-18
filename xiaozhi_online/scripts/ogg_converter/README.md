# Công cụ Chuyển đổi Âm thanh OGG cho XiaoZhi AI

Script này hỗ trợ chuyển đổi âm thanh hàng loạt sang định dạng OGG tương thích với thiết bị XiaoZhi.

Dựa trên thư viện Python `ffmpeg-python`, **yêu cầu** cài đặt môi trường `ffmpeg`.

## Cài đặt và Sử dụng

### 1. Tạo môi trường ảo (Virtualenv)
```bash
python -m venv venv
# Trên Windows:
venv\Scripts\activate
# Trên Linux/macOS:
source venv/bin/activate
```

### 2. Cài đặt thư viện
```bash
pip install ffmpeg-python
```

### 3. Khởi chạy công cụ
```bash
python ogg_covertor.py
```
