# Bảng Phân vùng Phiên bản 2 (Partition Table Version 2)

Phiên bản này mang lại những cải tiến quan trọng so với v1 bằng cách bổ sung thêm phân vùng `assets` để hỗ trợ tải tài nguyên động qua mạng và tối ưu hóa bố cục phân vùng cho các dung lượng Flash khác nhau.

## Những Thay đổi Chính so với v1

### Các cải tiến nổi bật
1. **Bổ sung phân vùng Assets**: Phân vùng `assets` mới dành riêng cho các tài nguyên có thể cập nhật linh hoạt từ máy chủ.
2. **Thay thế phân vùng Model**: Phân vùng `model` cũ (960KB) được thay thế hoàn toàn bằng phân vùng `assets` dung lượng lớn hơn nhiều.
3. **Tối ưu dung lượng phân vùng App**: Điều chỉnh kích thước các phân vùng ứng dụng để dành nhiều không gian cho tài nguyên đồ họa và âm thanh.
4. **Tăng cường tính linh hoạt**: Hỗ trợ cập nhật nội dung động mà không cần nạp lại toàn bộ firmware.

### Chức năng của Phân vùng Assets
Phân vùng `assets` chứa:
- **Mô hình từ khóa đánh thức (Wake word models)**: Có thể tùy biến và tải qua mạng.
- **Tệp giao diện người dùng (Theme files)**:
  - Phông chữ văn bản và icon fonts
  - Hiệu ứng âm thanh và tệp audio
  - Hình nền và các phần tử đồ họa UI
  - Bộ biểu cảm cảm xúc (Emoji packs)
  - Tệp cấu hình ngôn ngữ
- **Cập nhật động (Dynamic Content)**: Tất cả tài nguyên có thể được cập nhật độc lập qua giao thức HTTP OTA.

## Bố cục Phân vùng Tiêu chuẩn

### Bản Flash 16MB Tiêu chuẩn (`16m.csv`)
- `nvs`: 16KB (Lưu cấu hình không bay hơi)
- `otadata`: 8KB (Dữ liệu quản lý chuyển đổi OTA)
- `phy_init`: 4KB (Dữ liệu khởi tạo tần số vô tuyến PHY)
- `ota_0`: 4MB (Phân vùng ứng dụng firmware 0)
- `ota_1`: 4MB (Phân vùng ứng dụng firmware 1)
- `assets`: 8MB (Phân vùng tài nguyên SPIFFS tải từ mạng)

### Bản Flash 8MB (`8m.csv`)
- `nvs`: 16KB
- `otadata`: 8KB
- `phy_init`: 4KB
- `ota_0`: 3MB
- `ota_1`: 3MB
- `assets`: 2MB

### Bản Flash 32MB (`32m.csv`)
- `nvsfactory`: 200KB
- `nvs`: 840KB
- `otadata`: 8KB
- `phy_init`: 4KB
- `ota_0`: 4MB
- `ota_1`: 4MB
- `assets`: 16MB