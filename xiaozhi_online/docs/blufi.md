# Cấu hình mạng BluFi (với `esp-wifi-connect`)

Tài liệu này giải thích cách kích hoạt và sử dụng BluFi (cấu hình WiFi thông qua kết nối Bluetooth BLE) trong firmware XiaoZhi, kết hợp với component nội bộ `esp-wifi-connect` dùng để quản lý kết nối WiFi và lưu trữ thông tin mạng. Xem chi tiết giao thức tại [Tài liệu chính thức của Espressif BluFi](https://docs.espressif.com/projects/esp-idf/en/stable/esp32/api-guides/ble/blufi.html).

## Điều kiện tiên quyết

- Chip và cấu hình firmware có hỗ trợ BLE.
- Trong `idf.py menuconfig`, bật mục `WiFi Configuration Method -> Esp Blufi` (`CONFIG_USE_ESP_BLUFI_WIFI_PROVISIONING=y`). Nếu muốn dùng BluFi, hãy tắt tùy chọn Hotspot trong cùng menu đó; nếu không chế độ cấu hình qua Điểm phát sóng (Hotspot) sẽ được ưu tiên theo mặc định.
- Giữ nguyên khởi tạo NVS và event-loop mặc định do hàm `app_main` của dự án cung cấp.
- Bắt buộc phải chọn đúng một trong hai cấu hình: `CONFIG_BT_BLUEDROID_ENABLED` hoặc `CONFIG_BT_NIMBLE_ENABLED` (hai cấu hình này loại trừ lẫn nhau).

## Luồng hoạt động (Workflow)

1. Điện thoại (sử dụng ứng dụng EspBlufi chính thức hoặc một client BluFi khác) kết nối tới thiết bị qua BLE và gửi thông tin SSID / mật khẩu WiFi đích. Điện thoại cũng có thể yêu cầu danh sách các mạng WiFi mà thiết bị quét được thông qua giao thức BluFi.
2. Trong sự kiện `ESP_BLUFI_EVENT_REQ_CONNECT_TO_AP`, thiết bị sẽ lưu thông tin xác thực vào `SsidManager` (được lưu bền vững vào NVS bởi component `esp-wifi-connect`).
3. Sau đó thiết bị khởi chạy `WifiStation` để quét và kết nối; tiến trình được gửi phản hồi ngược lại qua kết nối BluFi.
4. Nếu kết nối thành công, thiết bị sẽ tự động kết nối vào WiFi mới. Nếu thất bại, mã trạng thái lỗi sẽ được gửi trả về.

## Các bước thực hiện

1. **Cấu hình**: Bật `Esp Blufi` trong `menuconfig`, sau đó biên dịch (build) và nạp (flash) firmware vào thiết bị.
2. **Kích hoạt chế độ cấu hình**: Ở lần khởi động đầu tiên khi chưa có thông tin WiFi trong bộ nhớ, thiết bị sẽ tự động chuyển sang chế độ chờ nhận cấu hình BluFi.
3. **Phía điện thoại**: Mở ứng dụng EspBlufi (hoặc client BluFi tương thích), quét và kết nối tới thiết bị, có thể bật mã hóa tùy ý, sau đó nhập SSID / mật khẩu WiFi và nhấn gửi.
4. **Quan sát kết quả**:
   - Thành công: BluFi thông báo kết nối thành công và thiết bị kết nối vào mạng WiFi.
   - Thất bại: BluFi thông báo thất bại; thử lại hoặc kiểm tra bộ phát WiFi (router).

## Lưu ý

- Không thể sử dụng đồng thời BluFi và phương thức cấu hình mạng qua Hotspot. Nếu cấu hình Hotspot đã được bật, thiết bị sẽ ưu tiên sử dụng Hotspot. Chỉ nên kích hoạt một phương thức cấu hình mạng trong `menuconfig`.
- Khi thực hiện kiểm thử lặp lại nhiều lần, hãy xóa hoặc ghi đè SSID đã lưu (trong NVS namespace `wifi`) để tránh thông tin cũ gây ảnh hưởng tới lần thử tiếp theo.
- Nếu bạn tự phát triển ứng dụng BluFi client riêng, hãy tuân theo định dạng khung giao thức chính thức được liên kết ở trên.
- Link tải ứng dụng EspBlufi có sẵn trong tài liệu chính thức của Espressif.
- Do API BluFi có sự thay đổi trong IDF 5.5.2, firmware được build bằng IDF 5.5.2 sẽ phát tên Bluetooth là `"Xiaozhi-Blufi"`, trong khi IDF 5.5.1 phát tên `"BLUFI_DEVICE"`.
