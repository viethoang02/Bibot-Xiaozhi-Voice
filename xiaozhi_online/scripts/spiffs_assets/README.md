# Trình đóng gói Phân vùng Tài nguyên SPIFFS (SPIFFS Assets Builder)

Script này được sử dụng để đóng gói phân vùng tài nguyên SPIFFS cho dự án XiaoZhi ESP32, gộp các tệp tài nguyên thành định dạng nhị phân có thể nạp và sử dụng trên thiết bị.

## Tính năng

- Xử lý mô hình mạng đánh thức giọng nói (WakeNet Model).
- Tích hợp các tệp phông chữ văn bản.
- Xử lý bộ sưu tập hình ảnh biểu cảm cảm xúc (Emoji).
- Tự động tạo tệp chỉ mục tài nguyên `index.json`.
- Đóng gói tạo thành tệp nhị phân cuối cùng `assets.bin`.

## Yêu cầu Môi trường

- Python 3.6+
- Các tệp tài nguyên tương ứng.

## Hướng dẫn Sử dụng

### Cú pháp cơ bản

```bash
./build.py --wakenet_model <thư_mục_wakenet_model> \
    --text_font <tệp_font_chữ> \
    --emoji_collection <thư_mục_bộ_emoji>
```

### Bảng tham số

| Tham số | Loại | Bắt buộc | Mô tả |
|---|---|---|---|
| `--wakenet_model` | Đường dẫn thư mục | Không | Thư mục chứa mô hình WakeNet |
| `--text_font` | Đường dẫn tệp | Không | Tệp phông chữ văn bản dạng nhị phân `.bin` |
| `--emoji_collection` | Đường dẫn thư mục | Không | Thư mục chứa hình ảnh Emoji |

### Ví dụ Thực tế

```bash
# Ví dụ đầy đủ tham số
./build.py \
    --wakenet_model ../../managed_components/espressif__esp-sr/model/wakenet_model/wn9_nihaoxiaozhi_tts \
    --text_font ../../components/xiaozhi-fonts/build/font_puhui_common_20_4.bin \
    --emoji_collection ../../components/xiaozhi-fonts/build/emojis_64/
```
