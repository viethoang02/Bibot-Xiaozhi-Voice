# Hướng dẫn tạo Bo mạch Tùy chỉnh (Custom Board Guide)

Tài liệu này hướng dẫn cách thêm một bo mạch phần cứng mới vào dự án trợ lý giọng nói XiaoZhi AI. Hiện tại XiaoZhi AI đã hỗ trợ hơn 70 loại bo mạch dòng ESP32 khác nhau; mỗi bo mạch được đặt trong một thư mục riêng biệt tại `main/boards/`.

## Quan trọng

> **Cảnh báo**: Đối với một bo mạch tùy chỉnh có cấu hình chân IO khác với bo mạch có sẵn, tuyệt đối không ghi đè lên cấu hình của bo mạch ban đầu. Luôn tạo một kiểu bo mạch mới - hoặc sử dụng mảng `builds` trong `config.json` để tạo ra tên firmware riêng biệt với các macro `sdkconfig` khác nhau. Dùng lệnh `python scripts/release.py [thư-mục-board]` để biên dịch và đóng gói firmware.
>
> Ghi đè cấu hình của bo mạch có sẵn là rất nguy hiểm vì các bản cập nhật OTA có thể thay thế firmware tùy chỉnh của bạn bằng firmware gốc của bo mạch đó. Mỗi bo mạch phải có định danh duy nhất và kênh cập nhật firmware riêng.

## Cấu trúc Thư mục

Một thư mục bo mạch thông thường sẽ chứa:

- `xxx_board.cc` - Mã nguồn khởi tạo cấp bo mạch và lớp kết nối điều khiển.
- `config.h` - Định nghĩa gán chân phần cứng và các cài đặt cấp bo mạch.
- `config.json` - Cấu hình biên dịch được sử dụng bởi `scripts/release.py`.
- `README.md` - Ghi chú cụ thể cho bo mạch.

Các bo mạch có thể nằm trực tiếp trong `main/boards/` hoặc được nhóm theo nhà sản xuất tại `main/boards/<nhà-sản-xuất>/<bo-mạch>/` (xem chi tiết tại phần [Thư mục con theo Nhà sản xuất](#thư-mục-con-theo-nhà-sản-xuất)).

## Các bước thực hiện

### 1. Tạo Thư mục Bo mạch

Tạo một thư mục mới trong `main/boards/` theo quy ước đặt tên `[hãng]-[model]` (ví dụ: `m5stack-tab5`):

```bash
mkdir main/boards/my-custom-board
```

### 2. Tạo các tệp cấu hình

#### config.h

Định nghĩa tất cả các thiết lập phần cứng trong `config.h`:

- Tốc độ lấy mẫu âm thanh và sơ đồ gán chân I2S.
- Địa chỉ I2C và chân kết nối Audio Codec.
- Chân kết nối Nút bấm và Đèn LED.
- Các thông số và chân kết nối Màn hình hiển thị.

Ví dụ tham khảo (từ `lichuang-c3-dev`):

```c
#ifndef _BOARD_CONFIG_H_
#define _BOARD_CONFIG_H_

#include <driver/gpio.h>

// Âm thanh (Audio)
#define AUDIO_INPUT_SAMPLE_RATE  24000
#define AUDIO_OUTPUT_SAMPLE_RATE 24000

#define AUDIO_I2S_GPIO_MCLK GPIO_NUM_10
#define AUDIO_I2S_GPIO_WS   GPIO_NUM_12
#define AUDIO_I2S_GPIO_BCLK GPIO_NUM_8
#define AUDIO_I2S_GPIO_DIN  GPIO_NUM_7
#define AUDIO_I2S_GPIO_DOUT GPIO_NUM_11

#define AUDIO_CODEC_PA_PIN       GPIO_NUM_13
#define AUDIO_CODEC_I2C_SDA_PIN  GPIO_NUM_0
#define AUDIO_CODEC_I2C_SCL_PIN  GPIO_NUM_1
#define AUDIO_CODEC_ES8311_ADDR  ES8311_CODEC_DEFAULT_ADDR

// Nút bấm (Buttons)
#define BOOT_BUTTON_GPIO        GPIO_NUM_9

// Màn hình hiển thị (Display)
#define DISPLAY_SPI_SCK_PIN     GPIO_NUM_3
#define DISPLAY_SPI_MOSI_PIN    GPIO_NUM_5
#define DISPLAY_DC_PIN          GPIO_NUM_6
#define DISPLAY_SPI_CS_PIN      GPIO_NUM_4

#define DISPLAY_WIDTH   320
#define DISPLAY_HEIGHT  240
#define DISPLAY_MIRROR_X true
#define DISPLAY_MIRROR_Y false
#define DISPLAY_SWAP_XY true

#define DISPLAY_OFFSET_X  0
#define DISPLAY_OFFSET_Y  0

#define DISPLAY_BACKLIGHT_PIN GPIO_NUM_2
#define DISPLAY_BACKLIGHT_OUTPUT_INVERT true

#endif // _BOARD_CONFIG_H_
```

#### config.json

Tệp `config.json` điều khiển quá trình build của `scripts/release.py`:

```json
{
    "target": "esp32s3",
    "builds": [
        {
            "name": "my-custom-board",
            "sdkconfig_append": [
                "CONFIG_ESPTOOLPY_FLASHSIZE_8MB=y",
                "CONFIG_PARTITION_TABLE_CUSTOM_FILENAME=\"partitions/v2/8m.csv\""
            ]
        }
    ]
}
```

**Ý nghĩa các trường**:
- `target`: Chip mục tiêu, phải khớp với phần cứng thực tế (`esp32`, `esp32s3`, `esp32c3`, `esp32c6`, `esp32p4`, ...).
- `name`: Tên gói firmware; thông thường trùng với tên thư mục bo mạch.
- `sdkconfig_append`: Các dòng cấu hình `sdkconfig` bổ sung được gộp vào cấu hình mặc định.

**Các mục `sdkconfig_append` phổ biến**:

```json
// Dung lượng bộ nhớ Flash
"CONFIG_ESPTOOLPY_FLASHSIZE_4MB=y"
"CONFIG_ESPTOOLPY_FLASHSIZE_8MB=y"
"CONFIG_ESPTOOLPY_FLASHSIZE_16MB=y"

// Bảng phân vùng (Partition table)
"CONFIG_PARTITION_TABLE_CUSTOM_FILENAME=\"partitions/v2/4m.csv\""
"CONFIG_PARTITION_TABLE_CUSTOM_FILENAME=\"partitions/v2/8m.csv\""
"CONFIG_PARTITION_TABLE_CUSTOM_FILENAME=\"partitions/v2/16m.csv\""

// Ngôn ngữ
"CONFIG_LANGUAGE_EN_US=y"
"CONFIG_LANGUAGE_ZH_CN=y"

// Cấu hình từ đánh thức (Wake word)
"CONFIG_USE_DEVICE_AEC=y"          // bật khử tiếng vang AEC trên thiết bị
"CONFIG_WAKE_WORD_DISABLED=y"      // tắt nhận diện từ đánh thức
```

### 3. Hiện thực Lớp Bo mạch (Board Class)

Tạo tệp `my_custom_board.cc` chứa phần triển khai của bo mạch.

Một lớp bo mạch cơ bản bao gồm:

1. **Khai báo lớp**: Kế thừa từ `WifiBoard` hoặc `Ml307Board`.
2. **Các hàm trợ giúp khởi tạo**: Khởi tạo I2C, màn hình, nút bấm, các công cụ IoT/MCP, v.v.
3. **Ghi đè hàm ảo (Virtual overrides)**: `GetAudioCodec()`, `GetDisplay()`, `GetBacklight()`, ...
4. **Đăng ký bo mạch**: `DECLARE_BOARD(ClassName)`.

```cpp
#include "wifi_board.h"
#include "codecs/es8311_audio_codec.h"
#include "display/lcd_display.h"
#include "application.h"
#include "button.h"
#include "config.h"
#include "mcp_server.h"

#include <esp_log.h>
#include <driver/i2c_master.h>
#include <driver/spi_common.h>

#define TAG "MyCustomBoard"

class MyCustomBoard : public WifiBoard {
private:
    i2c_master_bus_handle_t codec_i2c_bus_;
    Button boot_button_;
    LcdDisplay* display_;

    void InitializeI2c() {
        i2c_master_bus_config_t i2c_bus_cfg = {
            .i2c_port = I2C_NUM_0,
            .sda_io_num = AUDIO_CODEC_I2C_SDA_PIN,
            .scl_io_num = AUDIO_CODEC_I2C_SCL_PIN,
            .clk_source = I2C_CLK_SRC_DEFAULT,
            .glitch_ignore_cnt = 7,
            .intr_priority = 0,
            .trans_queue_depth = 0,
            .flags = {
                .enable_internal_pullup = 1,
            },
        };
        ESP_ERROR_CHECK(i2c_new_master_bus(&i2c_bus_cfg, &codec_i2c_bus_));
    }

    void InitializeSpi() {
        spi_bus_config_t buscfg = {};
        buscfg.mosi_io_num = DISPLAY_SPI_MOSI_PIN;
        buscfg.miso_io_num = GPIO_NUM_NC;
        buscfg.sclk_io_num = DISPLAY_SPI_SCK_PIN;
        buscfg.quadwp_io_num = GPIO_NUM_NC;
        buscfg.quadhd_io_num = GPIO_NUM_NC;
        buscfg.max_transfer_sz = DISPLAY_WIDTH * DISPLAY_HEIGHT * sizeof(uint16_t);
        ESP_ERROR_CHECK(spi_bus_initialize(SPI2_HOST, &buscfg, SPI_DMA_CH_AUTO));
    }

    void InitializeButtons() {
        boot_button_.OnClick([this]() {
            auto& app = Application::GetInstance();
            if (app.GetDeviceState() == kDeviceStateStarting) {
                EnterWifiConfigMode();
                return;
            }
            app.ToggleChatState();
        });
    }

    void InitializeDisplay() {
        esp_lcd_panel_io_handle_t panel_io = nullptr;
        esp_lcd_panel_handle_t panel = nullptr;

        esp_lcd_panel_io_spi_config_t io_config = {};
        io_config.cs_gpio_num = DISPLAY_SPI_CS_PIN;
        io_config.dc_gpio_num = DISPLAY_DC_PIN;
        io_config.spi_mode = 2;
        io_config.pclk_hz = 80 * 1000 * 1000;
        io_config.trans_queue_depth = 10;
        io_config.lcd_cmd_bits = 8;
        io_config.lcd_param_bits = 8;
        ESP_ERROR_CHECK(esp_lcd_new_panel_io_spi(SPI2_HOST, &io_config, &panel_io));

        esp_lcd_panel_dev_config_t panel_config = {};
        panel_config.reset_gpio_num = GPIO_NUM_NC;
        panel_config.rgb_ele_order = LCD_RGB_ELEMENT_ORDER_RGB;
        panel_config.bits_per_pixel = 16;
        ESP_ERROR_CHECK(esp_lcd_new_panel_st7789(panel_io, &panel_config, &panel));

        esp_lcd_panel_reset(panel);
        esp_lcd_panel_init(panel);
        esp_lcd_panel_invert_color(panel, true);
        esp_lcd_panel_swap_xy(panel, DISPLAY_SWAP_XY);
        esp_lcd_panel_mirror(panel, DISPLAY_MIRROR_X, DISPLAY_MIRROR_Y);

        display_ = new SpiLcdDisplay(panel_io, panel,
                                    DISPLAY_WIDTH, DISPLAY_HEIGHT,
                                    DISPLAY_OFFSET_X, DISPLAY_OFFSET_Y,
                                    DISPLAY_MIRROR_X, DISPLAY_MIRROR_Y, DISPLAY_SWAP_XY);
    }

    void InitializeTools() {
        // Đăng ký các MCP tool ở đây; xem docs/mcp-usage.md.
    }

public:
    MyCustomBoard() : boot_button_(BOOT_BUTTON_GPIO) {
        InitializeI2c();
        InitializeSpi();
        InitializeDisplay();
        InitializeButtons();
        InitializeTools();
        GetBacklight()->SetBrightness(100);
    }

    virtual AudioCodec* GetAudioCodec() override {
        static Es8311AudioCodec audio_codec(
            codec_i2c_bus_,
            I2C_NUM_0,
            AUDIO_INPUT_SAMPLE_RATE,
            AUDIO_OUTPUT_SAMPLE_RATE,
            AUDIO_I2S_GPIO_MCLK,
            AUDIO_I2S_GPIO_BCLK,
            AUDIO_I2S_GPIO_WS,
            AUDIO_I2S_GPIO_DOUT,
            AUDIO_I2S_GPIO_DIN,
            AUDIO_CODEC_PA_PIN,
            AUDIO_CODEC_ES8311_ADDR);
        return &audio_codec;
    }

    virtual Display* GetDisplay() override {
        return display_;
    }

    virtual Backlight* GetBacklight() override {
        static PwmBacklight backlight(DISPLAY_BACKLIGHT_PIN, DISPLAY_BACKLIGHT_OUTPUT_INVERT);
        return &backlight;
    }
};

DECLARE_BOARD(MyCustomBoard);
```

### 4. Đăng ký vào Hệ thống Build

#### Thêm mục Kconfig

Trong `main/Kconfig.projbuild`, thêm một mục vào khối `choice BOARD_TYPE`:

```kconfig
choice BOARD_TYPE
    prompt "Board Type"
    default BOARD_TYPE_BREAD_COMPACT_WIFI
    help
        Board type.

    # ... các mục khác ...

    config BOARD_TYPE_MY_CUSTOM_BOARD
        bool "My Custom Board"
        depends on IDF_TARGET_ESP32S3  # chọn đúng target tương ứng
endchoice
```

#### Thêm nhánh trong CMakeLists.txt

Mở `main/CMakeLists.txt` và thêm cấu hình nhận diện bo mạch:

```cmake
elseif(CONFIG_BOARD_TYPE_MY_CUSTOM_BOARD)
    set(BOARD_TYPE "my-custom-board")                # phải trùng với tên thư mục
    set(BUILTIN_TEXT_FONT font_puhui_basic_20_4)     # chọn phông chữ hiển thị
    set(BUILTIN_ICON_FONT font_awesome_20_4)
    set(DEFAULT_EMOJI_COLLECTION twemoji_64)         # tùy chọn cho biểu cảm
```

**Hướng dẫn chọn Phông chữ và Emoji**:

Chọn kích thước font phù hợp với độ phân giải màn hình:
- Nhỏ (128x64 OLED): `font_puhui_basic_14_1` / `font_awesome_14_1`
- Vừa nhỏ (240x240): `font_puhui_basic_16_4` / `font_awesome_16_4`
- Vừa (240x320): `font_puhui_basic_20_4` / `font_awesome_20_4`
- Lớn (480x320+): `font_puhui_basic_30_4` / `font_awesome_30_4`

Bộ sưu tập Emoji:
- `twemoji_32` - 32x32 pixels (màn hình nhỏ).
- `twemoji_64` - 64x64 pixels (màn hình lớn).

### 5. Biên dịch và Nạp Firmware

#### Cách 1 - Dùng `idf.py` thủ công

1. Đặt chip mục tiêu:
   ```bash
   idf.py set-target esp32s3     # Cho ESP32-S3
   idf.py set-target esp32c3     # Cho ESP32-C3
   idf.py set-target esp32       # Cho ESP32
   ```

2. Dọn sạch cấu hình cũ:
   ```bash
   idf.py fullclean
   ```

3. Chọn bo mạch qua menuconfig:
   ```bash
   idf.py menuconfig
   ```
   Tìm đến `Xiaozhi Assistant -> Board Type` và chọn bo mạch của bạn.

4. Biên dịch và nạp firmware:
   ```bash
   idf.py build
   idf.py flash monitor
   ```

#### Cách 2 - Dùng `release.py` (Khuyến nghị)

Nếu thư mục bo mạch đã có tệp `config.json`, bạn có thể build và đóng gói tự động:

```bash
python scripts/release.py my-custom-board
```

### 6. Viết tài liệu README

Tạo tệp `README.md` bên trong thư mục bo mạch để mô tả phần cứng, chân kết nối và lưu ý cần thiết.

## Thư mục con theo Nhà sản xuất

Các bo mạch có thể được nhóm theo thư mục nhà sản xuất tại `main/boards/<nhà-sản-xuất>/<bo-mạch>/` (ví dụ: `main/boards/waveshare/esp32-p4-nano/`).

Để kích hoạt cấu trúc này, chỉ cần đặt biến `MANUFACTURER` trong `main/CMakeLists.txt`:

```cmake
elseif(CONFIG_BOARD_TYPE_WAVESHARE_ESP32_P4_NANO)
    set(MANUFACTURER "waveshare")
    set(BOARD_TYPE "esp32-p4-nano")
    set(BUILTIN_TEXT_FONT font_puhui_basic_30_4)
    set(BUILTIN_ICON_FONT font_awesome_30_4)
    set(DEFAULT_EMOJI_COLLECTION twemoji_64)
```

## Các Component dùng chung

Trong `main/boards/common/` cung cấp sẵn nhiều component tái sử dụng:

### Driver màn hình
Hỗ trợ các IC điều khiển phổ biến: ST7789 (SPI), ILI9341 (SPI), SH8601 (QSPI), v.v.

### Audio Codec
- `Es8311AudioCodec` (phổ biến nhất)
- `Es8374AudioCodec`
- `Es8388AudioCodec`
- `Es8389AudioCodec`
- `BoxAudioCodec` (ES7210 mic array + combo codec trên bo ESP-Box)
- `NoAudioCodec` (I2S trực tiếp không qua codec ngoài)
- `DummyAudioCodec` (dành cho bo mạch không có âm thanh)

### Quản lý nguồn điện
- `Axp2101` IC quản lý nguồn.
- `Sy6970` IC quản lý sạc pin.
- `AdcBatteryMonitor` - Giám sát điện áp pin qua ADC.
- `PowerSaveTimer` / `SleepTimer` - Hỗ trợ chế độ ngủ tiết kiệm điện (light-sleep).

### Kết nối mạng
- `WifiBoard` - Lớp cơ sở chỉ dùng WiFi.
- `Ml307Board` / `Nt26Board` - Lớp cơ sở dùng modem 4G.
- `DualNetworkBoard` - Lớp cơ sở chuyển đổi linh hoạt WiFi / 4G.
- `RndisBoard` - Mạng RNDIS qua cổng USB (ESP32-S3 / ESP32-P4).

### Hỗ trợ ngoại vi đầu vào
- `Button` - Nút bấm tiêu chuẩn (click, nhấn giữ, nhấp nhiều lần).
- `Knob` - Núm xoay mã hóa xung (Rotary encoder).
- `PressToTalkMcpTool` - Công cụ nhấn để nói tự động đăng ký qua MCP.

## Xử lý sự cố thường gặp (Troubleshooting)

1. **Màn hình hiển thị sai màu hoặc lệch hình** - Kiểm tra cấu hình SPI, hoán đổi RGB/BGR, đảo màu (`invert_color`) và tọa độ bù `DISPLAY_OFFSET`.
2. **Không có âm thanh** - Kiểm tra chân kết nối I2S, chân kích hoạt công suất (PA enable) và địa chỉ I2C của codec.
3. **Không kết nối được WiFi** - Kiểm tra lại thông tin SSID/mật khẩu và phương thức cấu hình mạng đã chọn.
4. **Không kết nối được đến máy chủ** - Kiểm tra địa chỉ WebSocket / MQTT endpoint trong cấu hình thiết bị.
