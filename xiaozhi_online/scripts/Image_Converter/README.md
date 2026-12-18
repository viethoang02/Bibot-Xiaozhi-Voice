# Công cụ Chuyển đổi Hình ảnh cho LVGL

Thư mục này chứa các script Python để chuyển đổi hình ảnh sang định dạng mã nguồn C tương thích với thư viện đồ họa LVGL.

## 1. LVGLImage (`LVGLImage.py`)
Script chuyển đổi trích xuất từ repository chính thức của [LVGL](https://github.com/lvgl/lvgl).

## 2. Giao diện Đồ họa Chuyển đổi (`lvgl_tools_gui.py`)
Giao diện đồ họa trực quan giúp chuyển đổi hàng loạt hình ảnh biểu cảm cho màn hình XiaoZhi.

### Tính năng
- Giao diện người dùng đồ họa thân thiện.
- Hỗ trợ chuyển đổi hàng loạt ảnh.
- Tự động nhận diện định dạng và bảng màu tối ưu.
- Hỗ trợ nhiều độ phân giải màn hình khác nhau.

### Hướng dẫn sử dụng

```bash
# Cài đặt thư viện
pip install -r requirements.txt

# Khởi chạy giao diện
python lvgl_tools_gui.py
```
