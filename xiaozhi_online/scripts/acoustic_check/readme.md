# Kiểm thử Sóng âm (Acoustic Test)

Công cụ giao diện đồ họa GUI này được sử dụng để nhận dữ liệu `pcm` từ thiết bị XiaoZhi truyền qua giao thức `udp` và chuyển đổi sang miền thời gian / miền tần số. Công cụ giúp ghi lại đoạn âm thanh để phân tích phổ tần số nhiễu và đánh giá độ chính xác khi truyền dữ liệu ASCII qua sóng âm.

Để kiểm thử trên firmware:
1. Bật cờ `USE_AUDIO_DEBUGGER` trong mã nguồn.
2. Đặt `AUDIO_DEBUG_UDP_SERVER` trỏ đến địa chỉ IP máy tính của bạn.