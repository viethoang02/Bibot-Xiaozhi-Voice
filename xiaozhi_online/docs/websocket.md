# Giao thức Truyền thông WebSocket (WebSocket Protocol)

Tài liệu này mô tả chi tiết giao thức truyền thông WebSocket giữa thiết bị XiaoZhi ESP32 và máy chủ Backend.

---

## 1. Luồng Hoạt động Tổng thể

1. **Khởi tạo Thiết bị**:
   - Thiết bị khởi động và khởi tạo các thành phần ngoại vi (âm thanh, màn hình, phím bấm).
   - Kết nối vào mạng WiFi.
   - Tạo đối tượng giao thức `WebsocketProtocol` (hiện thực giao diện `Protocol`).

2. **Mở kết nối WebSocket**:
   - Khi có sự kiện bắt đầu phiên hội thoại (từ khóa đánh thức hoặc bấm nút), thiết bị gọi `OpenAudioChannel()`.
   - Thiết lập các header yêu cầu (`Authorization`, `Protocol-Version`, `Device-Id`, `Client-Id`).
   - Kết nối tới địa chỉ máy chủ WebSocket.

3. **Gửi tin nhắn bắt tay "hello" từ thiết bị**:
   ```json
   {
     "type": "hello",
     "version": 1,
     "features": {
       "mcp": true,
       "aec": true
     },
     "transport": "websocket",
     "audio_params": {
       "format": "opus",
       "sample_rate": 16000,
       "channels": 1,
       "frame_duration": 60
     }
   }
   ```

4. **Máy chủ phản hồi "hello"**:
   ```json
   {
     "type": "hello",
     "transport": "websocket",
     "session_id": "xxx",
     "audio_params": {
       "format": "opus",
       "sample_rate": 24000,
       "channels": 1,
       "frame_duration": 60
     }
   }
   ```

5. **Truyền nhận dữ liệu trong phiên hội thoại**:
   - **Dữ liệu nhị phân (Binary Frames)**: Mang các khung âm thanh nén chuẩn Opus.
   - **Dữ liệu văn bản (Text JSON Frames)**: Mang các bản tin trạng thái, kết quả nhận diện giọng nói (STT), luồng trả lời của trợ lý (TTS/LLM), lệnh MCP và cảnh báo.

---

## 2. Các Headers Yêu cầu

- `Authorization`: Token xác thực (dạng `Bearer <token>`).
- `Protocol-Version`: Phiên bản giao thức truyền thông.
- `Device-Id`: Địa chỉ MAC phần cứng của thiết bị.
- `Client-Id`: Chuỗi UUID định danh client.

---

## 3. Cấu trúc các Bản tin JSON

### 3.1 Thiết bị gửi lên Máy chủ (Device -> Server)

1. **Listen (Bắt đầu / Dừng thu âm)**:
   ```json
   {
     "session_id": "xxx",
     "type": "listen",
     "state": "start",
     "mode": "auto"
   }
   ```

2. **Abort (Ngắt lời / Hủy phát giọng nói)**:
   ```json
   {
     "session_id": "xxx",
     "type": "abort",
     "reason": "wake_word_detected"
   }
   ```

3. **MCP (Gọi công cụ IoT / Trả về kết quả)**:
   ```json
   {
     "session_id": "xxx",
     "type": "mcp",
     "payload": {
       "jsonrpc": "2.0",
       "id": 1,
       "result": {
         "content": [{ "type": "text", "text": "true" }],
         "isError": false
       }
     }
   }
   ```

### 3.2 Máy chủ gửi xuống Thiết bị (Server -> Device)

1. **STT (Kết quả chuyển giọng nói thành văn bản)**:
   ```json
   {
     "session_id": "xxx",
     "type": "stt",
     "text": "Thời tiết hôm nay thế nào?"
   }
   ```

2. **LLM (Cảm xúc & Biểu cảm hiển thị)**:
   ```json
   {
     "session_id": "xxx",
     "type": "llm",
     "emotion": "happy",
     "text": "😀"
   }
   ```

3. **TTS (Trạng thái và phụ đề phát giọng nói)**:
   - Bắt đầu phát: `{"session_id": "xxx", "type": "tts", "state": "start"}`
   - Hiển thị phụ đề: `{"session_id": "xxx", "type": "tts", "state": "sentence_start", "text": "Hôm nay trời nắng đẹp."}`
   - Kết thúc: `{"session_id": "xxx", "type": "tts", "state": "stop"}`

4. **Alert (Thông báo cảnh báo hiển thị lên màn hình)**:
   ```json
   {
     "session_id": "xxx",
     "type": "alert",
     "status": "Warning",
     "message": "Pin yếu, vui lòng cắm sạc",
     "emotion": "sad"
   }
   ```

---

## 4. Máy Trạng thái Thiết bị (Device State Machine)

Các trạng thái hoạt động chính:
- `kDeviceStateStarting`: Thiết bị đang khởi động.
- `kDeviceStateWifiConfiguring`: Đang ở chế độ cấu hình WiFi.
- `kDeviceStateIdle`: Trạng thái nghỉ, chờ kích hoạt.
- `kDeviceStateConnecting`: Đang kết nối tới máy chủ.
- `kDeviceStateListening`: Đang lắng nghe người dùng nói.
- `kDeviceStateSpeaking`: Đang phát giọng nói phản hồi của AI.
- `kDeviceStateUpgrading`: Đang trong tiến trình cập nhật firmware OTA.
