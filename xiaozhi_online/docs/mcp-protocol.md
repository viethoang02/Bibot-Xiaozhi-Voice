# Luồng tương tác Giao thức MCP (Model Context Protocol)

Trong dự án này, giao thức MCP được sử dụng giữa Backend API (MCP Client) và thiết bị ESP32 (MCP Server) để cho phép Backend phát hiện và gọi các khả năng (công cụ/tools) mà thiết bị cung cấp.

## Định dạng Tin nhắn (Message Format)

Từ `main/protocols/protocol.cc` và `main/mcp_server.cc`, các tin nhắn MCP được đóng gói bên trong tầng truyền tải cơ sở (WebSocket hoặc MQTT). Nội dung dữ liệu bên trong tuân theo đặc tả chuẩn [JSON-RPC 2.0](https://www.jsonrpc.org/specification).

Cấu trúc tổng thể của tin nhắn:

```json
{
  "session_id": "...",   // id phiên làm việc
  "type": "mcp",         // giá trị cố định "mcp"
  "payload": {           // dữ liệu JSON-RPC 2.0
    "jsonrpc": "2.0",
    "method": "...",     // tên phương thức ("initialize", "tools/list", "tools/call", ...)
    "params": { ... },   // tham số đầu vào (cho request)
    "id": ...,           // id định danh yêu cầu (cho request và response)
    "result": { ... },   // kết quả khi thực thi thành công (response)
    "error": { ... }     // thông tin lỗi nếu thất bại (response)
  }
}
```

Các trường trong `payload` tuân thủ JSON-RPC 2.0 chuẩn:

- `jsonrpc`: Luôn là `"2.0"`.
- `method`: Tên phương thức được gọi (trong request).
- `params`: Tham số có cấu trúc dạng đối tượng (trong request).
- `id`: Mã định danh yêu cầu; được gửi phản hồi lại trong response.
- `result`: Dữ liệu trả về khi thành công (trong response).
- `error`: Thông tin chi tiết lỗi (trong response).

## Luồng Tương tác Chi tiết

1. **Kết nối và Thông báo Khả năng**
   - **Thời điểm**: Ngay sau khi thiết bị khởi động và kết nối thành công tới Backend.
   - **Chiều**: Thiết bị -> Backend.
   - **Tin nhắn**: Thiết bị gửi tin nhắn hello của tầng transport, thông báo các tính năng được hỗ trợ. Khả năng hỗ trợ MCP được đánh dấu qua `"mcp": true` trong đối tượng `features`.
   - **Ví dụ (transport hello):**
     ```json
     {
       "type": "hello",
       "version": 1,
       "features": {
         "mcp": true
       },
       "transport": "websocket",
       "audio_params": { ... },
       "session_id": "..."
     }
     ```

2. **Khởi tạo phiên làm việc MCP (Initialize Session)**
   - **Thời điểm**: Sau khi Backend nhận biết thiết bị có hỗ trợ MCP. Thường là yêu cầu MCP đầu tiên.
   - **Chiều**: Backend -> Thiết bị.
   - **Phương thức**: `initialize`
   - **Tin nhắn yêu cầu:**
     ```json
     {
       "jsonrpc": "2.0",
       "method": "initialize",
       "params": {
         "capabilities": {
           "vision": {
             "url": "...",   // endpoint tải ảnh camera (phải là http url)
             "token": "..."  // token bảo mật
           }
         }
       },
       "id": 1
     }
     ```
   - **Phản hồi từ thiết bị:**
     ```json
     {
       "jsonrpc": "2.0",
       "id": 1,
       "result": {
         "protocolVersion": "2024-11-05",
         "capabilities": {
           "tools": {}
         },
         "serverInfo": {
           "name": "...",    // tên thiết bị (BOARD_NAME)
           "version": "..."  // phiên bản firmware
         }
       }
     }
     ```

3. **Khám phá danh sách công cụ (Tools Discovery)**
   - **Thời điểm**: Khi Backend cần lấy danh sách các công cụ mà thiết bị hỗ trợ và cấu trúc schema của chúng.
   - **Chiều**: Backend -> Thiết bị.
   - **Phương thức**: `tools/list`
   - **Tham số yêu cầu**:
     - `cursor` (chuỗi, tùy chọn): Con trỏ phân trang. Rỗng ở yêu cầu đầu tiên.
     - `withUserTools` (boolean, tùy chọn, mặc định `false`): Nếu là `true`, thiết bị sẽ trả về thêm cả các công cụ dành riêng cho người dùng (User-only tools).
   - **Tin nhắn yêu cầu:**
     ```json
     {
       "jsonrpc": "2.0",
       "method": "tools/list",
       "params": {
         "cursor": "",
         "withUserTools": false
       },
       "id": 2
     }
     ```
   - **Phản hồi từ thiết bị:**
     ```json
     {
       "jsonrpc": "2.0",
       "id": 2,
       "result": {
         "tools": [
           {
             "name": "self.get_device_status",
             "description": "Lấy trạng thái thiết bị",
             "inputSchema": { ... }
           },
           {
             "name": "self.audio_speaker.set_volume",
             "description": "Điều chỉnh âm lượng loa",
             "inputSchema": { ... }
           }
         ],
         "nextCursor": "..."
       }
     }
     ```

4. **Gọi thực thi công cụ (Tool Call)**
   - **Thời điểm**: Khi Backend/AI muốn kích hoạt một chức năng cụ thể trên thiết bị.
   - **Chiều**: Backend -> Thiết bị.
   - **Phương thức**: `tools/call`
   - **Tin nhắn yêu cầu:**
     ```json
     {
       "jsonrpc": "2.0",
       "method": "tools/call",
       "params": {
         "name": "self.audio_speaker.set_volume",
         "arguments": {
           "volume": 50
         }
       },
       "id": 3
     }
     ```
   - **Phản hồi khi thành công:**
     ```json
     {
       "jsonrpc": "2.0",
       "id": 3,
       "result": {
         "content": [
           { "type": "text", "text": "true" }
         ],
         "isError": false
       }
     }
     ```
   - **Phản hồi khi gặp lỗi:**
     ```json
     {
       "jsonrpc": "2.0",
       "id": 3,
       "error": {
         "code": -32601,
         "message": "Unknown tool: self.non_existent_tool"
       }
     }
     ```

5. **Thông báo chủ động từ thiết bị (Device-initiated notifications)**
   - **Thời điểm**: Thiết bị thông báo các sự kiện nội bộ cho Backend (ví dụ thay đổi trạng thái).
   - **Chiều**: Thiết bị -> Backend.
   - **Phương thức**: Thường có tiền tố `notifications/...`.
   - **Đặc điểm**: Không có trường `id` trong payload JSON-RPC.
   - **Ví dụ:**
     ```json
     {
       "jsonrpc": "2.0",
       "method": "notifications/state_changed",
       "params": {
         "newState": "idle",
         "oldState": "connecting"
       }
     }
     ```

## Công cụ dành riêng cho người dùng (User-only Tools)

Máy chủ MCP trên thiết bị phân loại hai nhóm công cụ:

- **Công cụ thông thường (Regular tools)** - Đăng ký qua `McpServer::AddTool`. Được trả về mặc định cho Backend và mô hình AI tự động gọi.
- **Công cụ đặc quyền (User-only tools)** - Đăng ký qua `McpServer::AddUserOnlyTool`. Ẩn trong danh sách mặc định để tránh AI tự ý gọi. Bao gồm: khởi động lại thiết bị (reboot), nâng cấp firmware (upgrade), chụp ảnh màn hình, v.v.

## Sơ đồ tuần tự (Sequence Diagram)

```mermaid
sequenceDiagram
    participant Device as Thiết bị ESP32
    participant BackendAPI as Backend API (Client)

    Note over Device, BackendAPI: Thiết lập kết nối WebSocket / MQTT

    Device->>BackendAPI: Hello (features.mcp = true)

    BackendAPI->>Device: Yêu cầu MCP Initialize
    Note over BackendAPI: method: initialize, params: { capabilities: ... }

    Device->>BackendAPI: Phản hồi MCP Initialize
    Note over Device: result: { protocolVersion, serverInfo, ... }

    BackendAPI->>Device: Yêu cầu MCP tools/list
    Note over BackendAPI: params: { cursor: "", withUserTools: false }

    Device->>BackendAPI: Phản hồi danh sách MCP tools
    Note over Device: result: { tools: [...], nextCursor: ... }

    BackendAPI->>Device: Yêu cầu MCP tools/call
    Note over BackendAPI: params: { name, arguments }

    alt Thực thi thành công
        Device->>BackendAPI: Phản hồi thành công tools/call
        Note over Device: result: { content, isError: false }
    else Xảy ra lỗi
        Device->>BackendAPI: Phản hồi lỗi tools/call
        Note over Device: error: { code, message }
    end
```
