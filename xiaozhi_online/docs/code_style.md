# Hướng dẫn Định dạng Mã nguồn (Code Style Guide)

## Công cụ định dạng mã nguồn

Dự án này sử dụng `clang-format` để duy trì phong cách viết mã đồng nhất và chuẩn hóa. Tệp `.clang-format` nằm ở thư mục gốc của dự án được xây dựng dựa trên hướng dẫn phong cách Google C++ kết hợp một vài tinh chỉnh đặc thù cho dự án.

### Cài đặt clang-format

Đảm bảo bạn đã cài đặt `clang-format` trước khi sử dụng:

- **Windows**:
  ```powershell
  winget install LLVM
  # hoặc dùng Chocolatey
  choco install llvm
  ```

- **Linux**:
  ```bash
  sudo apt install clang-format              # Ubuntu/Debian
  sudo dnf install clang-tools-extra         # Fedora
  ```

- **macOS**:
  ```bash
  brew install clang-format
  ```

### Cách sử dụng

1. **Định dạng một tệp đơn lẻ**:
   ```bash
   clang-format -i path/to/your/file.cpp
   ```

2. **Định dạng toàn bộ dự án**:
   ```bash
   # Chạy từ thư mục gốc của dự án
   find main -iname '*.h' -o -iname '*.cc' | xargs clang-format -i
   ```

3. **Kiểm tra định dạng mà không sửa đổi tệp (hữu ích cho CI / pre-commit)**:
   ```bash
   clang-format --dry-run -Werror path/to/your/file.cpp
   ```

### Tích hợp vào IDE

- **Visual Studio Code**:
  1. Cài đặt extension C/C++.
  2. Đặt cấu hình `C_Cpp.formatting` thành `clangFormat` trong phần cài đặt.
  3. Có thể bật thêm tùy chọn `editor.formatOnSave` để tự động định dạng khi lưu file.

- **CLion**:
  1. Mở `Editor > Code Style > C/C++` trong phần Settings.
  2. Chọn `Formatter` là `clang-format`.
  3. Chọn tùy chọn "use the .clang-format file in the project".

### Quy chuẩn chính

- Thụt lề (Indent) 4 khoảng trắng (spaces).
- Độ rộng dòng tối đa 100 ký tự.
- Đặt dấu ngoặc nhọn `{` cùng dòng với câu lệnh điều khiển (Attach-style braces).
- Dấu con trỏ và tham chiếu đặt sát kiểu dữ liệu (căn lề trái).
- Các lệnh `#include` được tự động sắp xếp.
- Bộ chỉ định phạm vi truy cập (Access specifiers như `public:`, `private:`) thụt vào -4 khoảng trắng.

### Lưu ý

1. Đảm bảo mã nguồn đã được định dạng trước khi commit lên git.
2. Không chỉnh sửa căn lề thủ công bằng tay sau khi đã chạy `clang-format`.
3. Để loại trừ một đoạn code khỏi việc tự động định dạng, bao bọc nó bằng:
   ```cpp
   // clang-format off
   đoạn mã của bạn
   // clang-format on
   ```

### Câu hỏi thường gặp (FAQ)

1. **Định dạng thất bại**:
   - Kiểm tra xem phiên bản `clang-format` có quá cũ không.
   - Đảm bảo tệp nguồn được lưu với bảng mã UTF-8.
   - Kiểm tra cú pháp của tệp `.clang-format`.

2. **Kết quả định dạng khác so với mong muốn**:
   - Xác minh xem tệp `.clang-format` ở thư mục gốc có được IDE nhận diện đúng không.
   - Đảm bảo không có tệp `.clang-format` nào khác ở các thư mục cấp cao hơn ghi đè lên cấu hình.

Mọi thắc mắc và đóng góp đều được hoan nghênh - vui lòng mở Issue hoặc gửi Pull Request!
