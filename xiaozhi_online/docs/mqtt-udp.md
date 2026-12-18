# Giao thức Truyền thông Kết hợp MQTT + UDP

Tài liệu này mô tả giao thức truyền thông kết hợp giữa MQTT và UDP giữa thiết bị XiaoZhi ESP32 và máy chủ: kênh MQTT truyền các bản tin điều khiển và dữ liệu JSON, kênh UDP truyền tải luồng âm thanh thời gian thực.

---

## 1. Tổng quan Kiến trúc

Giao thức sử dụng cấu trúc kênh đôi (Dual-channel):

- **MQTT**: Đảm nhận truyền tin nhắn điều khiển, đồng bộ trạng thái thiết bị, payload JSON.
- **UDP**: Đảm nhận truyền tải âm thanh thời gian thực (Real-time Audio) được mã hóa.

### 1.1 Đặc điểm nổi bật

- **Thiết kế kênh đôi tách biệt**: Tách rời luồng điều khiển và luồng âm thanh giúp độ trễ âm thanh đạt mức tối thiểu.
- **Mã hóa an toàn**: Luồng âm thanh UDP được mã hóa bằng thuật toán AES-CTR.
- **Quản lý số thứ tự (Sequence Numbers)**: Chống tấn công phát lại (Replay Attack) và chống xáo trộn gói tin.
- **Tự động kết nối lại**: Tự động khôi phục kết nối MQTT khi mất kết nối mạng.

---

## 2. Luồng Hoạt động Tổng thể

```mermaid
sequenceDiagram
    participant Device as Thiết bị ESP32
    participant MQTT as MQTT Broker
    participant UDP as Máy chủ UDP

    Note over Device, UDP: 1. Thiết lập kết nối MQTT
    Device->>MQTT: Kết nối MQTT
    MQTT->>Device: Đã kết nối

    Note over Device, UDP: 2. Yêu cầu mở kênh âm thanh
    Device->>MQTT: Tin nhắn Hello (type: "hello", transport: "udp")
    MQTT->>Device: Phản hồi Hello (Địa chỉ UDP + Khóa mã hóa)

    Note over Device, UDP: 3. Thiết lập kênh truyền UDP
    Device->>UDP: Kết nối UDP
    UDP->>Device: Xác nhận kết nối

    Note over Device, UDP: 4. Truyền luồng âm thanh (Audio Streaming)
    loop Luồng âm thanh hai chiều
        Device->>UDP: Dữ liệu âm thanh mã hóa (Opus)
        UDP->>Device: Dữ liệu âm thanh mã hóa (Opus)
    end

    Note over Device, UDP: 5. Trao đổi lệnh điều khiển
    par Điều khiển
        Device->>MQTT: Bản tin Listen / TTS / MCP
        MQTT->>Device: Phản hồi STT / TTS / MCP / Alert
    end

    Note over Device, UDP: 6. Đóng phiên làm việc
    Device->>MQTT: Goodbye
    Device->>UDP: Ngắt kết nối
```

---

## 3. Kênh Điều khiển MQTT

### 3.1 Thiết lập kết nối

Thiết bị kết nối đến Broker qua:
- **Endpoint**: Địa chỉ Host và Port của MQTT Broker.
- **Client ID**: Định danh duy nhất của thiết bị.
- **Username / Password**: Tài khoản và mật khẩu xác thực.
- **Keep Alive**: Chu kỳ gửi nhịp tim (mặc định 240 giây).

### 3.2 Bắt tay (Hello Exchange)

#### 3.2.1 Thiết bị -> Máy chủ
```json
{
  "type": "hello",
  "version": 3,
  "transport": "udp",
  "features": {
    "mcp": true,
    "aec": true
  },
  "audio_params": {
    "format": "opus",
    "sample_rate": 16000,
    "channels": 1,
    "frame_duration": 60
  }
}
```

#### 3.2.2 Máy chủ -> Thiết bị
```json
{
  "type": "hello",
  "transport": "udp",
  "session_id": "xxx",
  "audio_params": {
    "format": "opus",
    "sample_rate": 24000,
    "channels": 1,
    "frame_duration": 60
  },
  "udp": {
    "server": "192.168.1.100",
    "port": 8888,
    "key": "0123456789ABCDEF0123456789ABCDEF",
    "nonce": "0123456789ABCDEF0123456789ABCDEF"
  }
}
```

---

## 4. Kênh Âm thanh UDP

### 4.1 Định dạng gói tin âm thanh đã mã hóa

```
| type (1B) | flags (1B) | payload_len (2B) | ssrc (4B) | timestamp (4B) | sequence (4B) |
| payload (payload_len bytes) |
```

- `type`: Loại gói tin, luôn là `0x01`.
- `payload_len`: Độ dài dữ liệu âm thanh Opus.
- `timestamp`: Mốc thời gian (ms).
- `sequence`: Số thứ tự gói tin tự tăng.
- `payload`: Dữ liệu âm thanh Opus đã được mã hóa bằng **AES-CTR**.

---

## 5. So sánh MQTT + UDP với WebSocket

| Đặc điểm | MQTT + UDP | WebSocket |
|---|---|---|
| Kênh điều khiển | MQTT | WebSocket (Text JSON) |
| Kênh âm thanh | UDP (Mã hóa AES-CTR) | WebSocket (Binary frames) |
| Độ trễ âm thanh | Cực thấp | Trung bình |
| Độ phức tạp | Cao | Thấp |
| Khả năng vượt tường lửa | Trung bình | Rất tốt |
| Tải mạng | Nhẹ và tối ưu | Chuẩn hóa |
