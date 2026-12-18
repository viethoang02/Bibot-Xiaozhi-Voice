# Hướng dẫn Sử dụng Giao thức MCP để Điều khiển Thiết bị IoT

> Tài liệu này mô tả cách lập trình điều khiển thiết bị IoT cho ESP32 bằng giao thức MCP. Chi tiết về định dạng bản tin xem tại [`mcp-protocol.md`](./mcp-protocol.md).

## Giới thiệu

MCP (Model Context Protocol) là giao thức tiêu chuẩn được khuyến nghị sử dụng để điều khiển IoT trong dự án này. Giao thức sử dụng chuẩn JSON-RPC 2.0 cho phép máy chủ Backend/AI tự động phát hiện danh sách công cụ (Tools) và gọi thực thi linh hoạt trên phần cứng.

## Đăng ký Công cụ (Tools) trên Thiết bị

Công cụ được đăng ký thông qua đối tượng Singleton `McpServer`. Có hai hàm API chính:

- `McpServer::AddTool`: Đăng ký công cụ thông thường, hiển thị trong danh sách mặc định để AI có thể tự động gọi khi cần.
- `McpServer::AddUserOnlyTool`: Đăng ký công cụ đặc quyền dành riêng cho người dùng thao tác qua app điều khiển, không cho phép AI tự động kích hoạt.

Chữ ký hàm:

```cpp
void AddTool(
    const std::string& name,           // Tên công cụ duy nhất, ví dụ self.dog.forward
    const std::string& description,    // Mô tả tự nhiên để AI hiểu khi nào nên gọi
    const PropertyList& properties,    // Danh sách tham số (hỗ trợ bool, int, string)
    std::function<ReturnValue(const PropertyList&)> callback // Hàm xử lý logic
);

void AddUserOnlyTool(
    const std::string& name,
    const std::string& description,
    const PropertyList& properties,
    std::function<ReturnValue(const PropertyList&)> callback
);
```

## Ví dụ Thực tế (Trên chó robot ESP-Hi)

```cpp
void InitializeTools() {
    auto& mcp_server = McpServer::GetInstance();

    // Ví dụ 1: Không có tham số - Điều khiển robot tiến lên
    mcp_server.AddTool("self.dog.forward",
        "Điều khiển robot tiến về phía trước",
        PropertyList(),
        [this](const PropertyList&) -> ReturnValue {
            servo_dog_ctrl_send(DOG_STATE_FORWARD, NULL);
            return true;
        });

    // Ví dụ 2: Có tham số - Đặt màu đèn LED RGB
    mcp_server.AddTool("self.light.set_rgb",
        "Thiết lập màu sắc đèn LED RGB",
        PropertyList({
            Property("r", kPropertyTypeInteger, 0, 255),
            Property("g", kPropertyTypeInteger, 0, 255),
            Property("b", kPropertyTypeInteger, 0, 255)
        }),
        [this](const PropertyList& properties) -> ReturnValue {
            int r = properties["r"].value<int>();
            int g = properties["g"].value<int>();
            int b = properties["b"].value<int>();
            led_on_ = true;
            SetLedColor(r, g, b);
            return true;
        });
}
```

## Các Công cụ Tích hợp Sẵn (Built-in Tools)

### Công cụ Mặc định (AI có thể gọi) - Từ `AddCommonTools`

| Tên Công cụ | Mô tả |
|-------------|-------|
| `self.get_device_status` | Trả về thông tin âm lượng, pin, wifi, trạng thái màn hình hiện tại. |
| `self.audio_speaker.set_volume` | Điều chỉnh âm lượng loa (`volume`: 0-100). |
| `self.screen.set_brightness` | Điều chỉnh độ sáng màn hình (`brightness`: 0-100). |
| `self.screen.set_theme` | Chuyển đổi giao diện sáng/tối (`theme`: `"light"` hoặc `"dark"`). |
| `self.camera.take_photo` | Chụp ảnh qua camera tích hợp và gửi về kèm câu hỏi phân tích hình ảnh. |

### Công cụ Dành riêng cho Người dùng - Từ `AddUserOnlyTools`

| Tên Công cụ | Mô tả |
|-------------|-------|
| `self.get_system_info` | Trả về thông tin chi tiết hệ thống (bộ nhớ, chip, xung nhịp). |
| `self.reboot` | Khởi động lại thiết bị. |
| `self.upgrade_firmware` | Tải firmware từ URL và tiến hành nạp nâng cấp OTA. |
| `self.screen.get_info` | Lấy kích thước và thuộc tính của màn hình hiển thị. |
| `self.screen.snapshot` | Chụp ảnh màn hình hiện tại dạng JPEG và upload lên máy chủ. |
| `self.screen.preview_image` | Tải và hiển thị ảnh từ một URL trực tiếp lên màn hình. |
| `self.assets.set_download_url` | Cập nhật đường dẫn tải tài nguyên cho phân vùng Assets. |

## Ví dụ JSON-RPC

### 1. Lấy danh sách công cụ
```json
{
  "jsonrpc": "2.0",
  "method": "tools/list",
  "params": { "cursor": "", "withUserTools": false },
  "id": 1
}
```

### 2. Gọi công cụ điều khiển
```json
{
  "jsonrpc": "2.0",
  "method": "tools/call",
  "params": {
    "name": "self.light.set_rgb",
    "arguments": { "r": 255, "g": 100, "b": 50 }
  },
  "id": 2
}
```
