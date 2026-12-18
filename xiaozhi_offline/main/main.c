#include <stdio.h>
#include <stdlib.h>
#include <stdarg.h>
#include <string.h>
#include <math.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"
#include "freertos/timers.h"
#include "freertos/semphr.h"

#include "esp_log.h"
#include "esp_err.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "esp_event.h"
#include "esp_netif.h"
#include "nvs_flash.h"
#include "esp_http_client.h"
#include "esp_http_server.h"
#include "esp_ota_ops.h"
#include "esp_mac.h"
#include "esp_rom_sys.h"
#include "esp_heap_caps.h"
#include "driver/gpio.h"
#include "driver/spi_master.h"
#include "driver/i2s_std.h"
#include "esp_lcd_panel_io.h"
#include "esp_lcd_panel_ops.h"
#include "esp_lcd_panel_vendor.h"

// TinyML Full-Integer INT8 KWS (tu train tren INMP441 cua Bibot)
#include "kws_engine.h"

#define TAG "VOICE_CAR_VN"

// ============================================================================
// NHUNG 7 FILE GIONG NOI TIENG VIET THAT (16kHz 16-bit mono PCM) TU FLASH
// ============================================================================
extern const uint8_t ready_pcm_start[]    asm("_binary_ready_pcm_start");
extern const uint8_t ready_pcm_end[]      asm("_binary_ready_pcm_end");
extern const uint8_t forward_pcm_start[]  asm("_binary_forward_pcm_start");
extern const uint8_t forward_pcm_end[]    asm("_binary_forward_pcm_end");
extern const uint8_t backward_pcm_start[] asm("_binary_backward_pcm_start");
extern const uint8_t backward_pcm_end[]   asm("_binary_backward_pcm_end");
extern const uint8_t left_pcm_start[]     asm("_binary_left_pcm_start");
extern const uint8_t left_pcm_end[]       asm("_binary_left_pcm_end");
extern const uint8_t right_pcm_start[]    asm("_binary_right_pcm_start");
extern const uint8_t right_pcm_end[]      asm("_binary_right_pcm_end");
extern const uint8_t stop_pcm_start[]     asm("_binary_stop_pcm_start");
extern const uint8_t stop_pcm_end[]       asm("_binary_stop_pcm_end");
extern const uint8_t shake_pcm_start[]    asm("_binary_shake_pcm_start");
extern const uint8_t shake_pcm_end[]      asm("_binary_shake_pcm_end");
extern const uint8_t wake_pcm_start[]     asm("_binary_wake_pcm_start");
extern const uint8_t wake_pcm_end[]       asm("_binary_wake_pcm_end");

// ============================================================================
// 1. CAU HINH WIFI & HTTP API CUA ARDUINO UNO R4 WIFI (KHOP stepper_car.py)
// ============================================================================
#define CAR_WIFI_SSID       "HappyDuck"
#define CAR_WIFI_PASS       "1231231231"
#define CAR_HTTP_HOST       "10.0.37.100"

#define OTA_AP_SSID         "Bibot-OTA"
#define OTA_AP_PASS         "12345678"
#define OTA_AP_IP_STR       "192.168.10.1"

#define CAR_SPR             1600    // Buoc / vong
#define CAR_ACC             3200    // Gia toc steps/s^2 (khop Arduino HappyDuck Tier-1)
#define CAR_DRIVE_RPM       90      // Toc do tien/lui
#define CAR_TURN_RPM        70      // Toc do re trai/phai
#define CAR_DRIVE_MS        3000    // Tu dong dung sau 3.0s khi tien/lui
#define CAR_TURN_MS         1500    // Tu dong dung sau 1.5s khi re trai/phai
#define CAR_KEEPALIVE_MS    250     // Keep-alive 4 Hz (giong Layer 2/3) tranh watchdog ~0.5-1s cua UNO R4
#define CAR_INVERT_MOTOR_1  0       // Giu nguyen dau r1 (cung dau r2 khi tien/lui)
#define CAR_INVERT_MOTOR_2  0       // Banh phai (INVERT_MOTOR_2 = False)

// ============================================================================
// 2. CAU HINH CHAN PHAN CUNG (KHOP 100% MACH HIEN TAI CUA BAN)
// ============================================================================
#define MIC_I2S_WS_PIN      GPIO_NUM_14
#define MIC_I2S_SCK_PIN     GPIO_NUM_13
#define MIC_I2S_SD_PIN      GPIO_NUM_9

#define SPK_I2S_DOUT_PIN    GPIO_NUM_7
#define SPK_I2S_BCLK_PIN    GPIO_NUM_15
#define SPK_I2S_LRCK_PIN    GPIO_NUM_16

#define LCD_CLK_PIN         GPIO_NUM_4
#define LCD_MOSI_PIN        GPIO_NUM_5
#define LCD_RST_PIN         GPIO_NUM_6
#define LCD_DC_PIN          GPIO_NUM_17
#define LCD_CS_PIN          GPIO_NUM_18
#define LCD_WIDTH           240
#define LCD_HEIGHT          240

#define NECK_EN_PIN         GPIO_NUM_10
#define NECK_STEP_PIN       GPIO_NUM_11
#define NECK_DIR_PIN        GPIO_NUM_12
#define NECK_STEPS_PER_REV  3200    // TMC2209 1/16 microstep = 3200 buoc/vong
#define NECK_MIN_ANGLE      -170
#define NECK_MAX_ANGLE      170

// ============================================================================
// 2.5 BO LOC NHIEU KHI NGHE 24/7 (Dong bo voi benchmark TinyML Window-CMN)
// ============================================================================
#define NOISE_GATE_RMS          180     // Nguong loc nhieu nen
#define WAKE_NOISE_GATE_RMS     240     // Nguong toi thieu cho HEY BIBOT
#define ACTIVE_FRAME_RMS        100     // Nguong tinh khung co tieng noi (20ms)
#define MIN_ACTIVE_FRAMES       10      // >= 200ms co tieng noi trong cua so 1.18s
#define KWS_CONF_DRIVE          0.78f   // Do tin cay cho lenh CHAY XE (2 cua so 80ms)
#define KWS_CONF_STOP           0.76f   // Do tin cay cho lenh DUNG LAI (2 cua so 80ms)
#define KWS_CONF_WAKE           0.80f   // Do tin cay cho HEY BIBOT (3 cua so 80ms)
#define KWS_WAKE_REQUIRED_WINS  3
#define KWS_CMD_REQUIRED_WINS   2
#define KWS_WAKE_MIN_MARGIN     0.40f
#define KWS_CMD_MIN_MARGIN      0.35f
#define KWS_MAX_NEG_PROB_SUM    0.20f
#define KWS_INFER_STRIDE_FRAMES 4       // Suy luan moi 4 khung (80 ms)
#define CMD_COOLDOWN_MS         1000    // Chong kich hoat kep
#define WAKE_WINDOW_MS          8000    // Cua so lang nghe lenh sau khi danh thuc (8s)

// ============================================================================
// 3. DANH SACH ID CAU LENH TIENG VIET & BIEU CAM MAT ROBOT
// ============================================================================
enum VoiceCmdId {
    CMD_FORWARD = 1,
    CMD_BACKWARD = 2,
    CMD_TURN_LEFT = 3,
    CMD_TURN_RIGHT = 4,
    CMD_STOP = 5,
    CMD_SHAKE_HEAD = 6,
    CMD_LOOK_LEFT = 7,
    CMD_LOOK_RIGHT = 8,
    CMD_LOOK_CENTER = 9,
    CMD_WAKE = 10,
};

typedef enum {
    VOICE_STATE_SLEEP = 0,
    VOICE_STATE_AWAKE = 1,
} voice_state_t;

typedef enum {
    FACE_IDLE = 0,
    FACE_LISTENING,
    FACE_HAPPY,
    FACE_LOOK_LEFT,
    FACE_LOOK_RIGHT,
    FACE_SURPRISED,
    FACE_STOP,
} face_expr_t;

typedef struct {
    const uint8_t *start;
    const uint8_t *end;
} pcm_clip_t;

typedef struct {
    char path[96];
    int duration_ms;
} http_cmd_t;

typedef struct {
    int type;   // 0 = move angle, 1 = shake head
    int angle;
} neck_cmd_t;

// ============================================================================
// GLOBAL HANDLES
// ============================================================================
static i2s_chan_handle_t rx_chan = NULL;
static i2s_chan_handle_t tx_chan = NULL;
static esp_lcd_panel_handle_t lcd_panel = NULL;
static uint16_t *lcd_fb = NULL;
static uint16_t *lcd_dma_strip = NULL;
static SemaphoreHandle_t lcd_dma_done_sem = NULL;

static volatile bool wifi_connected = false;
static char esp_ip_str[20] = "0.0.0.0";
static volatile bool is_speaking = false;
static volatile bool car_is_moving = false;
static volatile bool ota_in_progress = false;
static volatile bool need_wifi_reconnect = false;
static volatile bool need_mic_diag = false;
static volatile int ap_client_count = 0;
static volatile int live_mic_rms = 0;
static volatile TickType_t detect_flash_until = 0;
static volatile voice_state_t voice_state = VOICE_STATE_SLEEP;
static volatile TickType_t wake_expire_tick = 0;
static volatile face_expr_t current_face = FACE_IDLE;
static volatile TickType_t face_expire_tick = 0;

static inline bool tick_reached(TickType_t now, TickType_t target) {
    return ((int32_t)(now - target) >= 0);
}

static QueueHandle_t http_queue = NULL;
static QueueHandle_t neck_queue = NULL;
static QueueHandle_t audio_queue = NULL;
static TimerHandle_t car_stop_timer = NULL;
static TimerHandle_t wifi_reconnect_timer = NULL;
static httpd_handle_t log_httpd = NULL;

static volatile bool capture_active = false;
static int16_t * volatile capture_pcm_dst = NULL;
static volatile int capture_target = 0;
static volatile int capture_written = 0;
static SemaphoreHandle_t capture_done_sem = NULL;
static SemaphoreHandle_t capture_mutex = NULL;

// ============================================================================
// RING BUFFER LOG KHONG DAY (XEM TAI http://<ESP32_IP>/ VA /log)
// ============================================================================
#define WEB_LOG_BUF_SIZE 4096
static char web_log_buf[WEB_LOG_BUF_SIZE];
static size_t web_log_len = 0;
static SemaphoreHandle_t web_log_mutex = NULL;

static void web_log(const char *fmt, ...) {
    char msg[220];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(msg, sizeof(msg), fmt, ap);
    va_end(ap);

    ESP_LOGI(TAG, "%s", msg);

    char line[256];
    long ms = (long)(esp_timer_get_time() / 1000LL);
    int n = snprintf(line, sizeof(line), "[%ldms] %s\n", ms, msg);
    if (n <= 0) return;
    if ((size_t)n >= sizeof(line)) n = (int)sizeof(line) - 1;

    if (web_log_mutex && xSemaphoreTake(web_log_mutex, pdMS_TO_TICKS(20)) == pdTRUE) {
        if (web_log_len + (size_t)n >= WEB_LOG_BUF_SIZE) {
            size_t drop = WEB_LOG_BUF_SIZE / 2;
            if (drop < (size_t)n + 1) drop = (size_t)n + 1;
            if (drop >= web_log_len) {
                web_log_len = 0;
            } else {
                memmove(web_log_buf, web_log_buf + drop, web_log_len - drop);
                web_log_len -= drop;
            }
        }
        memcpy(web_log_buf + web_log_len, line, (size_t)n);
        web_log_len += (size_t)n;
        web_log_buf[web_log_len] = '\0';
        xSemaphoreGive(web_log_mutex);
    }
}

// ============================================================================
// VE KHUON MAT ROBOT BIEU CAM LEN MAN HINH ST7789 240x240
// ============================================================================
static inline uint16_t rgb565_be(uint8_t r, uint8_t g, uint8_t b) {
    uint16_t c = ((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3);
    return (uint16_t)((c >> 8) | (c << 8));
}

static void fb_clear_face_area(uint16_t color) {
    int limit = LCD_WIDTH * (LCD_HEIGHT - 10);
    for (int i = 0; i < limit; i++) lcd_fb[i] = color;
}

static void fb_fill_round_rect(int x0, int y0, int w, int h, int r, uint16_t color) {
    int x1 = x0 + w - 1, y1 = y0 + h - 1;
    if (r * 2 > w) r = w / 2;
    if (r * 2 > h) r = h / 2;
    for (int y = y0; y <= y1; y++) {
        if (y < 0 || y >= LCD_HEIGHT - 10) continue;
        for (int x = x0; x <= x1; x++) {
            if (x < 0 || x >= LCD_WIDTH) continue;
            bool inside = true;
            int dx = 0, dy = 0;
            if (x < x0 + r && y < y0 + r) { dx = x0 + r - x; dy = y0 + r - y; inside = (dx * dx + dy * dy <= r * r); }
            else if (x > x1 - r && y < y0 + r) { dx = x - (x1 - r); dy = y0 + r - y; inside = (dx * dx + dy * dy <= r * r); }
            else if (x < x0 + r && y > y1 - r) { dx = x0 + r - x; dy = y - (y1 - r); inside = (dx * dx + dy * dy <= r * r); }
            else if (x > x1 - r && y > y1 - r) { dx = x - (x1 - r); dy = y - (y1 - r); inside = (dx * dx + dy * dy <= r * r); }
            if (inside) lcd_fb[y * LCD_WIDTH + x] = color;
        }
    }
}

static void fb_fill_circle(int cx, int cy, int r, uint16_t color) {
    for (int y = cy - r; y <= cy + r; y++) {
        if (y < 0 || y >= LCD_HEIGHT - 10) continue;
        for (int x = cx - r; x <= cx + r; x++) {
            if (x < 0 || x >= LCD_WIDTH) continue;
            int dx = x - cx, dy = y - cy;
            if (dx * dx + dy * dy <= r * r) lcd_fb[y * LCD_WIDTH + x] = color;
        }
    }
}

static bool IRAM_ATTR lcd_on_color_trans_done(esp_lcd_panel_io_handle_t panel_io,
                                              esp_lcd_panel_io_event_data_t *edata,
                                              void *user_ctx) {
    BaseType_t hp_task_woken = pdFALSE;
    if (lcd_dma_done_sem) {
        xSemaphoreGiveFromISR(lcd_dma_done_sem, &hp_task_woken);
    }
    return (hp_task_woken == pdTRUE);
}

static void send_lcd_strip(int y_start, const uint16_t *src_rows) {
    if (!lcd_panel || !lcd_dma_strip) return;
    memcpy(lcd_dma_strip, src_rows, LCD_WIDTH * 10 * sizeof(uint16_t));
    if (lcd_dma_done_sem) {
        xSemaphoreTake(lcd_dma_done_sem, 0);
    }
    esp_lcd_panel_draw_bitmap(lcd_panel, 0, y_start, LCD_WIDTH, y_start + 10, lcd_dma_strip);
    if (lcd_dma_done_sem) {
        xSemaphoreTake(lcd_dma_done_sem, pdMS_TO_TICKS(100));
    }
}

static void render_rms_bar(int rms) {
    if (!lcd_panel || !lcd_fb) return;
    const uint16_t BLACK    = rgb565_be(0, 0, 0);
    const uint16_t TRACK    = rgb565_be(32, 38, 46);
    const uint16_t DIM_CYAN = rgb565_be(0, 120, 150);
    const uint16_t GREEN    = rgb565_be(40, 255, 110);
    const uint16_t WHITE    = rgb565_be(255, 255, 255);

    int clamped = rms;
    if (clamped < 0) clamped = 0;
    if (clamped > 400) clamped = 400;
    int bar_w = (clamped * 232) / 400;
    int gate_x = 4 + (NOISE_GATE_RMS * 232) / 400;
    uint16_t bar_col = (rms >= NOISE_GATE_RMS) ? GREEN : DIM_CYAN;

    for (int y = LCD_HEIGHT - 10; y < LCD_HEIGHT; y++) {
        uint16_t *row = &lcd_fb[y * LCD_WIDTH];
        for (int x = 0; x < LCD_WIDTH; x++) {
            if (y >= LCD_HEIGHT - 8 && y < LCD_HEIGHT - 2 && x >= 4 && x < 236) {
                row[x] = (x < 4 + bar_w) ? bar_col : TRACK;
            } else {
                row[x] = BLACK;
            }
            if (x >= gate_x && x <= gate_x + 1 && y >= LCD_HEIGHT - 9) {
                row[x] = WHITE;
            }
        }
    }
    send_lcd_strip(LCD_HEIGHT - 10, &lcd_fb[(LCD_HEIGHT - 10) * LCD_WIDTH]);
}

static void render_face(face_expr_t expr, bool blink) {
    if (!lcd_panel || !lcd_fb) return;

    const uint16_t BLACK  = rgb565_be(0, 0, 0);
    const uint16_t CYAN   = rgb565_be(0, 225, 255);
    const uint16_t GREEN  = rgb565_be(40, 255, 110);
    const uint16_t ORANGE = rgb565_be(255, 160, 0);
    const uint16_t LIME   = rgb565_be(140, 255, 40);
    const uint16_t YELLOW = rgb565_be(255, 230, 0);
    const uint16_t RED    = rgb565_be(255, 60, 60);
    const uint16_t WHITE  = rgb565_be(255, 255, 255);

    fb_clear_face_area(BLACK);
    // Cham bao trang thai WiFi UNO R4 (Xanh = OK, Do = Mat mang)
    fb_fill_circle(220, 18, 7, wifi_connected ? GREEN : RED);
    if (voice_state == VOICE_STATE_AWAKE || expr == FACE_LISTENING) {
        // Cham vang goc tren trai: da thuc sau "Hey Bibot"
        fb_fill_circle(20, 18, 7, YELLOW);
    } else if (detect_flash_until != 0 && !tick_reached(xTaskGetTickCount(), detect_flash_until)) {
        // Cham cam nhay nhanh: TinyML KWS vua bat duoc am thanh/tu khoa (du conf thap)
        fb_fill_circle(20, 18, 7, ORANGE);
    }

    int lx = 68, rx = 172, cy = 122;
    int ew = 58, eh = 72;

    if (blink) {
        fb_fill_round_rect(lx - ew / 2, cy - 5, ew, 10, 5, CYAN);
        fb_fill_round_rect(rx - ew / 2, cy - 5, ew, 10, 5, CYAN);
    } else {
        switch (expr) {
            case FACE_HAPPY:
                fb_fill_circle(lx, cy + 5, 32, GREEN);
                fb_fill_circle(lx, cy + 17, 28, BLACK);
                fb_fill_circle(rx, cy + 5, 32, GREEN);
                fb_fill_circle(rx, cy + 17, 28, BLACK);
                fb_fill_round_rect(104, 172, 32, 10, 5, GREEN);
                break;
            case FACE_LOOK_LEFT:
                fb_fill_round_rect(lx - 18 - ew / 2, cy - eh / 2, ew, eh, 20, CYAN);
                fb_fill_round_rect(rx - 18 - ew / 2, cy - eh / 2, ew, eh, 20, CYAN);
                fb_fill_circle(lx - 28, cy - 12, 8, WHITE);
                fb_fill_circle(rx - 28, cy - 12, 8, WHITE);
                break;
            case FACE_LOOK_RIGHT:
                fb_fill_round_rect(lx + 18 - ew / 2, cy - eh / 2, ew, eh, 20, CYAN);
                fb_fill_round_rect(rx + 18 - ew / 2, cy - eh / 2, ew, eh, 20, CYAN);
                fb_fill_circle(lx + 28, cy - 12, 8, WHITE);
                fb_fill_circle(rx + 28, cy - 12, 8, WHITE);
                break;
            case FACE_SURPRISED:
                fb_fill_circle(lx, cy, 34, ORANGE);
                fb_fill_circle(rx, cy, 34, ORANGE);
                fb_fill_circle(lx, cy, 12, BLACK);
                fb_fill_circle(rx, cy, 12, BLACK);
                fb_fill_circle(120, 178, 12, ORANGE);
                break;
            case FACE_STOP:
                fb_fill_round_rect(lx - 30, cy - 22, 60, 44, 10, RED);
                fb_fill_round_rect(rx - 30, cy - 22, 60, 44, 10, RED);
                break;
            case FACE_LISTENING:
                // Mat sang xanh-vang mo to tap trung cho lenh sau "Hey Bibot"
                fb_fill_round_rect(lx - (ew + 8) / 2, cy - (eh + 8) / 2, ew + 8, eh + 8, 24, LIME);
                fb_fill_round_rect(rx - (ew + 8) / 2, cy - (eh + 8) / 2, ew + 8, eh + 8, 24, LIME);
                fb_fill_circle(lx, cy - 10, 11, WHITE);
                fb_fill_circle(rx, cy - 10, 11, WHITE);
                fb_fill_round_rect(108, 174, 24, 6, 3, LIME);
                break;
            case FACE_IDLE:
            default:
                fb_fill_round_rect(lx - ew / 2, cy - eh / 2, ew, eh, 22, CYAN);
                fb_fill_round_rect(rx - ew / 2, cy - eh / 2, ew, eh, 22, CYAN);
                fb_fill_circle(lx - 10, cy - 16, 9, WHITE);
                fb_fill_circle(rx - 10, cy - 16, 9, WHITE);
                break;
        }
    }
    // Dong bo tung dai 10 dong bang callback DMA (4.8KB Internal DMA RAM, KHONG bi race -> mat het nhieu!)
    for (int y = 0; y < LCD_HEIGHT - 10; y += 10) {
        send_lcd_strip(y, &lcd_fb[y * LCD_WIDTH]);
    }
}

static void set_face(face_expr_t expr, int hold_ms) {
    current_face = expr;
    face_expire_tick = (hold_ms > 0) ? (xTaskGetTickCount() + pdMS_TO_TICKS(hold_ms)) : 0;
}

static void init_display_lcd(void) {
    lcd_dma_done_sem = xSemaphoreCreateBinary();
    lcd_dma_strip = (uint16_t *)heap_caps_malloc(LCD_WIDTH * 10 * sizeof(uint16_t), MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);

    spi_bus_config_t buscfg = {
        .mosi_io_num = LCD_MOSI_PIN,
        .miso_io_num = GPIO_NUM_NC,
        .sclk_io_num = LCD_CLK_PIN,
        .quadwp_io_num = GPIO_NUM_NC,
        .quadhd_io_num = GPIO_NUM_NC,
        .max_transfer_sz = LCD_WIDTH * 10 * sizeof(uint16_t),
    };
    ESP_ERROR_CHECK(spi_bus_initialize(SPI3_HOST, &buscfg, SPI_DMA_CH_AUTO));

    esp_lcd_panel_io_handle_t io_handle = NULL;
    esp_lcd_panel_io_spi_config_t io_cfg = {
        .cs_gpio_num = LCD_CS_PIN,
        .dc_gpio_num = LCD_DC_PIN,
        .spi_mode = 0,
        .pclk_hz = 20 * 1000 * 1000,
        .trans_queue_depth = 1,
        .on_color_trans_done = lcd_on_color_trans_done,
        .lcd_cmd_bits = 8,
        .lcd_param_bits = 8,
    };
    ESP_ERROR_CHECK(esp_lcd_new_panel_io_spi(SPI3_HOST, &io_cfg, &io_handle));

    esp_lcd_panel_dev_config_t panel_cfg = {
        .reset_gpio_num = LCD_RST_PIN,
        .rgb_ele_order = LCD_RGB_ELEMENT_ORDER_RGB,
        .bits_per_pixel = 16,
    };
    ESP_ERROR_CHECK(esp_lcd_new_panel_st7789(io_handle, &panel_cfg, &lcd_panel));
    ESP_ERROR_CHECK(esp_lcd_panel_reset(lcd_panel));
    ESP_ERROR_CHECK(esp_lcd_panel_init(lcd_panel));
    ESP_ERROR_CHECK(esp_lcd_panel_invert_color(lcd_panel, true));
    ESP_ERROR_CHECK(esp_lcd_panel_mirror(lcd_panel, true, true));
    ESP_ERROR_CHECK(esp_lcd_panel_set_gap(lcd_panel, 0, 80));
    ESP_ERROR_CHECK(esp_lcd_panel_disp_on_off(lcd_panel, true));

    // Cap phat framebuffer 115KB tren 8MB PSRAM ngoai (KHONG lay Internal DMA RAM cua WiFi!)
    lcd_fb = (uint16_t *)heap_caps_malloc(LCD_WIDTH * LCD_HEIGHT * sizeof(uint16_t), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!lcd_fb) lcd_fb = (uint16_t *)malloc(LCD_WIDTH * LCD_HEIGHT * sizeof(uint16_t));
    if (lcd_fb) memset(lcd_fb, 0, LCD_WIDTH * LCD_HEIGHT * sizeof(uint16_t));
}

static void display_task(void *arg) {
    face_expr_t last_expr = (face_expr_t)-1;
    bool last_wifi = !wifi_connected;
    bool last_flash = false;
    voice_state_t last_voice_state = (voice_state_t)-1;
    int blink_counter = 0;

    while (1) {
        if (ota_in_progress) {
            vTaskDelay(pdMS_TO_TICKS(100));
            continue;
        }
        if (need_wifi_reconnect && !wifi_connected) {
            need_wifi_reconnect = false;
            esp_wifi_connect();
        }
        TickType_t now = xTaskGetTickCount();
        face_expr_t base_face = (voice_state == VOICE_STATE_AWAKE) ? FACE_LISTENING : FACE_IDLE;
        bool flash_active = (detect_flash_until != 0) && !tick_reached(now, detect_flash_until);

        if (face_expire_tick != 0) {
            if (tick_reached(now, face_expire_tick)) {
                current_face = base_face;
                face_expire_tick = 0;
            }
        } else if (current_face != base_face) {
            current_face = base_face;
        }

        if (current_face != last_expr || wifi_connected != last_wifi ||
            voice_state != last_voice_state || flash_active != last_flash) {
            render_face(current_face, false);
            last_expr = current_face;
            last_wifi = wifi_connected;
            last_voice_state = voice_state;
            last_flash = flash_active;
            blink_counter = 0;
        } else if (current_face == FACE_IDLE) {
            blink_counter++;
            if (blink_counter >= 32) {
                render_face(FACE_IDLE, true);
                vTaskDelay(pdMS_TO_TICKS(110));
                render_face(FACE_IDLE, false);
                blink_counter = 0;
            }
        }
        render_rms_bar(live_mic_rms);
        vTaskDelay(pdMS_TO_TICKS(100));
    }
}

// ============================================================================
// PHAT GIONG NOI TIENG VIET THAT QUA LOA MAX98357A (TASK RIENG, KHONG BLOCK)
// ============================================================================
static void play_voice_clip(const uint8_t *start, const uint8_t *end) {
    if (!audio_queue) return;
    pcm_clip_t clip = { .start = start, .end = end };
    // Xoa clip cu neu dang doi phat de phat cau moi nhat ngay
    xQueueReset(audio_queue);
    xQueueSend(audio_queue, &clip, 0);
}

static void audio_play_task(void *arg) {
    pcm_clip_t clip;
    uint8_t zeros[512];
    memset(zeros, 0, sizeof(zeros));

    while (1) {
        if (xQueueReceive(audio_queue, &clip, portMAX_DELAY) == pdTRUE) {
            if (!tx_chan || !clip.start || clip.end <= clip.start) continue;

            is_speaking = true; // Tam khoa nhan dien mic trong luc loa dang noi
            i2s_channel_enable(tx_chan);

            const uint8_t *ptr = clip.start;
            size_t remain = (size_t)(clip.end - clip.start);
            while (remain > 0) {
                if (ota_in_progress) break;
                size_t chunk = (remain > 1024) ? 1024 : remain;
                size_t written = 0;
                i2s_channel_write(tx_chan, ptr, chunk, &written, pdMS_TO_TICKS(200));
                ptr += chunk;
                remain -= chunk;
            }

            // Day 1 khoang im lang sach buffer DMA roi tat kenh TX -> khong bao gio bi re/lap
            for (int k = 0; k < 4; k++) {
                size_t written = 0;
                i2s_channel_write(tx_chan, zeros, sizeof(zeros), &written, pdMS_TO_TICKS(50));
            }
            i2s_channel_disable(tx_chan);
            vTaskDelay(pdMS_TO_TICKS(120));
            is_speaking = false;
        }
    }
}

// ============================================================================
// DIEU KHIEN XE QUA HTTP API -> ARDUINO UNO R4 WIFI (CAR_HTTP_HOST)
// ============================================================================
static void queue_http_path(const char *path, int duration_ms) {
    if (!http_queue) return;
    http_cmd_t cmd;
    strncpy(cmd.path, path, sizeof(cmd.path) - 1);
    cmd.path[sizeof(cmd.path) - 1] = '\0';
    cmd.duration_ms = duration_ms;
    xQueueSend(http_queue, &cmd, 0);
}

static void car_stop_timer_cb(TimerHandle_t xTimer) {
    // Khong goi ESP_LOGI trong Tmr Svc (stack nho) -> day thang vao queue cho http_worker in log
    car_is_moving = false;
    queue_http_path("/stop", 0);
}

static void car_send_rpm(int left_rpm, int right_rpm, int duration_ms) {
    if (car_stop_timer) xTimerStop(car_stop_timer, 0);

    car_is_moving = true;
    int r1 = CAR_INVERT_MOTOR_1 ? -left_rpm : left_rpm;
    int r2 = CAR_INVERT_MOTOR_2 ? -right_rpm : right_rpm;

    char path[96];
    snprintf(path, sizeof(path), "/set?spr=%d&acc=%d&r1=%d&r2=%d", CAR_SPR, CAR_ACC, r1, r2);
    queue_http_path(path, duration_ms);

    if (duration_ms > 0 && car_stop_timer) {
        xTimerChangePeriod(car_stop_timer, pdMS_TO_TICKS(duration_ms), 0);
        xTimerStart(car_stop_timer, 0);
    }
}

static void car_stop_now(bool emergency) {
    if (car_stop_timer) xTimerStop(car_stop_timer, 0);
    car_is_moving = false;
    if (http_queue) xQueueReset(http_queue); // Xoa lenh chay cu con ton trong queue de DUNG uu tien so 1
    queue_http_path(emergency ? "/estop" : "/stop", 0);
}

static bool send_http_get(const char *path, int timeout_ms, bool silent) {
    char url[128];
    snprintf(url, sizeof(url), "http://%s%s", CAR_HTTP_HOST, path);
    if (!silent) {
        web_log("HTTP GET -> %s", url);
    }

    esp_http_client_config_t cfg = {
        .url = url,
        .timeout_ms = timeout_ms,
        .method = HTTP_METHOD_GET,
    };
    esp_http_client_handle_t client = esp_http_client_init(&cfg);
    if (!client) {
        return false;
    }

    esp_err_t err = esp_http_client_perform(client);
    bool ok = (err == ESP_OK || err == ESP_ERR_HTTP_CONNECTION_CLOSED || err == ESP_ERR_HTTP_EAGAIN);
    if (!silent) {
        if (ok) {
            web_log("UNO R4 da nhan lenh OK!");
        } else {
            web_log("Loi gui HTTP toi UNO R4: %s", esp_err_to_name(err));
        }
    }
    esp_http_client_cleanup(client);
    return ok;
}

static void http_worker_task(void *arg) {
    http_cmd_t cmd;
    bool driving_active = false;
    char active_drive_path[96] = {0};
    int64_t drive_end_us = 0;
    int64_t next_keepalive_us = 0;

    while (1) {
        if (xQueueReceive(http_queue, &cmd, pdMS_TO_TICKS(driving_active ? 25 : 200)) == pdTRUE) {
            if (ota_in_progress) {
                driving_active = false;
                continue;
            }
            if (!wifi_connected) {
                web_log("Chua ket noi WiFi %s! Bo qua lenh: %s", CAR_WIFI_SSID, cmd.path);
                driving_active = false;
                continue;
            }

            bool is_stop_cmd = (strcmp(cmd.path, "/stop") == 0) || (strcmp(cmd.path, "/estop") == 0);
            if (is_stop_cmd) {
                driving_active = false;
                car_is_moving = false;
                active_drive_path[0] = '\0';
            }

            bool ok = send_http_get(cmd.path, 3000, false);
            if (ok && !is_stop_cmd && cmd.duration_ms > 0) {
                int64_t now_us = esp_timer_get_time();
                strncpy(active_drive_path, cmd.path, sizeof(active_drive_path) - 1);
                active_drive_path[sizeof(active_drive_path) - 1] = '\0';
                drive_end_us = now_us + (int64_t)cmd.duration_ms * 1000LL;
                next_keepalive_us = now_us + (int64_t)CAR_KEEPALIVE_MS * 1000LL;
                driving_active = true;
            }
            continue;
        }

        if (driving_active && !ota_in_progress && wifi_connected) {
            int64_t now_us = esp_timer_get_time();
            if (now_us >= drive_end_us) {
                driving_active = false;
                car_is_moving = false;
                active_drive_path[0] = '\0';
                send_http_get("/stop", 3000, false);
            } else if (active_drive_path[0] != '\0' && now_us >= next_keepalive_us) {
                send_http_get(active_drive_path, 1000, true);
                int64_t finish_us = esp_timer_get_time();
                int64_t next_t = now_us + (int64_t)CAR_KEEPALIVE_MS * 1000LL;
                next_keepalive_us = (next_t < finish_us + 50000LL) ? (finish_us + 50000LL) : next_t;
            }
        }
    }
}

// ============================================================================
// DIEU KHIEN CO XOAY TMC2209
// ============================================================================
static int neck_current_angle = 0;

static int map_val(long x, long in_min, long in_max, long out_min, long out_max) {
    if (in_max == in_min) return (int)out_min;
    return (int)((x - in_min) * (out_max - out_min) / (in_max - in_min) + out_min);
}

static void neck_rotate_rel(float deg, int min_us, int max_us) {
    long steps = lroundf(fabsf(deg) * NECK_STEPS_PER_REV / 360.0f);
    if (steps <= 0) return;

    gpio_set_level(NECK_DIR_PIN, deg > 0 ? 1 : 0);
    gpio_set_level(NECK_EN_PIN, 0);
    vTaskDelay(pdMS_TO_TICKS(5));

    long accel = steps / 3;
    if (accel > 200) accel = 200;

    for (long i = 0; i < steps; i++) {
        int d = min_us;
        if (i < accel) d = map_val(i, 0, accel, max_us, min_us);
        else if (i > steps - accel) d = map_val(steps - i, 0, accel, max_us, min_us);

        gpio_set_level(NECK_STEP_PIN, 1);
        esp_rom_delay_us(5);
        gpio_set_level(NECK_STEP_PIN, 0);
        esp_rom_delay_us(d);
        if ((i % 100) == 0) taskYIELD();
    }
}

static void neck_worker_task(void *arg) {
    neck_cmd_t cmd;
    while (1) {
        if (xQueueReceive(neck_queue, &cmd, portMAX_DELAY) == pdTRUE) {
            if (cmd.type == 0) {
                int target = cmd.angle;
                if (target < NECK_MIN_ANGLE) target = NECK_MIN_ANGLE;
                if (target > NECK_MAX_ANGLE) target = NECK_MAX_ANGLE;
                int delta = target - neck_current_angle;
                if (delta != 0) {
                    neck_rotate_rel((float)delta, 450, 1400);
                    neck_current_angle = target;
                }
            } else {
                int saved = neck_current_angle;
                neck_rotate_rel(-35.0f, 350, 1000);
                neck_rotate_rel(70.0f, 350, 1000);
                neck_rotate_rel(-70.0f, 350, 1000);
                neck_rotate_rel(35.0f, 350, 1000);
                neck_current_angle = saved;
            }
            // Tat dong giu co (EN=1) khi dung yen de tiet kiem pin 9.4V cho 2 banh xe TB6560!
            vTaskDelay(pdMS_TO_TICKS(100));
            gpio_set_level(NECK_EN_PIN, 1);
        }
    }
}

static void neck_send_cmd(int type, int angle) {
    if (!neck_queue) return;
    neck_cmd_t cmd = { .type = type, .angle = angle };
    xQueueSend(neck_queue, &cmd, 0);
}

// ============================================================================
// HTTP DEBUG & WI-FI OTA SERVER (XEM LOG + NAP FIRMWARE KHONG CAN CAP USB)
// ============================================================================
static esp_err_t web_root_handler(httpd_req_t *req) {
    httpd_resp_set_type(req, "text/html; charset=utf-8");
    const esp_partition_t *running = esp_ota_get_running_partition();
    const char *slot_name = running ? running->label : "unknown";

    static const char html_page_fmt[] =
        "<!DOCTYPE html><html><head><meta charset='utf-8'>"
        "<meta name='viewport' content='width=device-width,initial-scale=1'>"
        "<title>Bibot Debug &amp; Wi-Fi OTA</title>"
        "<style>"
        "body{font-family:monospace;background:#111;color:#eee;padding:12px;margin:0 auto;max-width:900px}"
        ".card{background:#1b1f27;padding:12px;border-radius:8px;margin-bottom:12px;border:1px solid #2e3440}"
        "pre{background:#0d1016;padding:10px;border-radius:6px;white-space:pre-wrap;font-size:13px;max-height:55vh;overflow:auto}"
        ".ok{color:#4f8;font-weight:bold} button{padding:7px 14px;background:#2e7d32;color:#fff;border:0;border-radius:5px;cursor:pointer}"
        "button:disabled{background:#555} progress{width:100%%;height:18px;margin-top:8px}"
        "</style></head><body>"
        "<div class='card'><h3>Bibot ESP32-S3 Offline — TinyML Full-INT8 KWS &amp; Wi-Fi OTA</h3>"
        "<div id='st'>Slot: <span class='ok'>%s</span> | AP: <b>" OTA_AP_IP_STR "</b> | STA: <b>%s</b></div>"
        "<div style='margin-top:8px'><button style='background:#1565c0' onclick=\"fetch('/reconnect',{method:'POST'})\">Ket noi lai UNO R4</button> "
        "<button style='background:#6a1b9a' onclick=\"fetch('/micdiag',{method:'POST'})\">Chan doan Mic</button></div></div>"
        "<div class='card'><b>Nap Firmware qua Wi-Fi (.bin):</b><br><br>"
        "<input type='file' id='bin' accept='.bin'> "
        "<button id='btn' onclick='up()'>Upload &amp; Flash OTA</button>"
        "<progress id='pg' value='0' max='100'></progress>"
        "<div id='msg' style='margin-top:6px'></div></div>"
        "<div class='card'><b>Live Log:</b><pre id='log'>Dang tai...</pre></div>"
        "<script>"
        "let busy=false;"
        "async function poll(){if(busy)return;try{"
        "const [s,l]=await Promise.all([fetch('/status').then(r=>r.json()),fetch('/log').then(r=>r.text())]);"
        "document.getElementById('st').innerHTML=`Slot: <span class='ok'>${s.slot}</span> | State: <span class='ok'>${s.state}</span> | RMS: <b>${s.rms}</b> (Gate=${s.gate}) | Xe: ${s.car_moving?'RUN':'STOP'} | AP: ${s.ap_ip} | STA: ${s.sta_ip}`;"
        "const el=document.getElementById('log');el.textContent=l;el.scrollTop=el.scrollHeight;"
        "}catch(e){}}"
        "setInterval(poll,1500);poll();"
        "function up(){const f=document.getElementById('bin').files[0];if(!f){alert('Chon file .bin truoc!');return;}"
        "busy=true;document.getElementById('btn').disabled=true;document.getElementById('msg').textContent='Dang nap OTA...';"
        "const x=new XMLHttpRequest();x.open('POST','/ota',true);"
        "x.upload.onprogress=e=>{if(e.lengthComputable)document.getElementById('pg').value=(e.loaded*100)/e.total;};"
        "x.onload=()=>{document.getElementById('msg').textContent=x.status===200?x.responseText:'Loi: '+x.responseText;if(x.status!==200){busy=false;document.getElementById('btn').disabled=false;}};"
        "x.onerror=()=>{document.getElementById('msg').textContent='Loi ket noi!';busy=false;document.getElementById('btn').disabled=false;};"
        "x.send(f);}"
        "</script></body></html>";

    char *page = (char *)malloc(sizeof(html_page_fmt) + 256);
    if (!page) {
        httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "OOM");
        return ESP_FAIL;
    }
    int len = snprintf(page, sizeof(html_page_fmt) + 256, html_page_fmt, slot_name, esp_ip_str);
    httpd_resp_send(req, page, len);
    free(page);
    return ESP_OK;
}

static esp_err_t web_status_handler(httpd_req_t *req) {
    httpd_resp_set_type(req, "application/json");
    const esp_partition_t *running = esp_ota_get_running_partition();
    char json[300];
    snprintf(json, sizeof(json),
             "{\"slot\":\"%s\",\"state\":\"%s\",\"rms\":%d,\"gate\":%d,\"car_moving\":%s,\"ap_clients\":%d,\"sta_ip\":\"%s\",\"ap_ip\":\"" OTA_AP_IP_STR "\"}",
             running ? running->label : "unknown",
             (voice_state == VOICE_STATE_AWAKE) ? "AWAKE" : "SLEEP",
             live_mic_rms,
             NOISE_GATE_RMS,
             car_is_moving ? "true" : "false",
             ap_client_count,
             esp_ip_str);
    httpd_resp_sendstr(req, json);
    return ESP_OK;
}

static esp_err_t web_reconnect_handler(httpd_req_t *req) {
    need_wifi_reconnect = true;
    web_log("Nguoi dung yeu cau ket noi lai WiFi %s...", CAR_WIFI_SSID);
    httpd_resp_set_type(req, "text/plain; charset=utf-8");
    httpd_resp_sendstr(req, "Dang ket noi lai " CAR_WIFI_SSID "...\n");
    return ESP_OK;
}

static esp_err_t web_micdiag_handler(httpd_req_t *req) {
    need_mic_diag = true;
    web_log("Nguoi dung yeu cau chan doan Mic INMP441...");
    httpd_resp_set_type(req, "text/plain; charset=utf-8");
    httpd_resp_sendstr(req, "Dang chan doan Mic...\n");
    return ESP_OK;
}

static esp_err_t web_capture_handler(httpd_req_t *req) {
    if (ota_in_progress) {
        httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "OTA in progress");
        return ESP_FAIL;
    }
    int ms = 1200;
    char query[64];
    if (httpd_req_get_url_query_str(req, query, sizeof(query)) == ESP_OK) {
        char val[16];
        if (httpd_query_key_value(query, "ms", val, sizeof(val)) == ESP_OK) {
            int parsed = atoi(val);
            if (parsed >= 500 && parsed <= 3000) {
                ms = parsed;
            }
        }
    }

    if (!capture_mutex || xSemaphoreTake(capture_mutex, pdMS_TO_TICKS(500)) != pdTRUE) {
        httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "Capture busy");
        return ESP_FAIL;
    }

    int total_samples = (16000 * ms) / 1000;
    uint32_t data_bytes = (uint32_t)total_samples * 2U;
    size_t total_bytes = 44U + (size_t)data_bytes;
    uint8_t *wav_buf = (uint8_t *)heap_caps_malloc(total_bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!wav_buf) wav_buf = (uint8_t *)malloc(total_bytes);
    if (!wav_buf) {
        xSemaphoreGive(capture_mutex);
        httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "OOM");
        return ESP_FAIL;
    }

    uint32_t riff_size = data_bytes + 36U;
    uint32_t fmt_size = 16U;
    uint16_t audio_fmt = 1U;
    uint16_t channels = 1U;
    uint32_t sample_rate = 16000U;
    uint32_t byte_rate = 32000U;
    uint16_t block_align = 2U;
    uint16_t bits_per_sample = 16U;
    memcpy(wav_buf + 0,  "RIFF", 4);
    memcpy(wav_buf + 4,  &riff_size, 4);
    memcpy(wav_buf + 8,  "WAVEfmt ", 8);
    memcpy(wav_buf + 16, &fmt_size, 4);
    memcpy(wav_buf + 20, &audio_fmt, 2);
    memcpy(wav_buf + 22, &channels, 2);
    memcpy(wav_buf + 24, &sample_rate, 4);
    memcpy(wav_buf + 28, &byte_rate, 4);
    memcpy(wav_buf + 32, &block_align, 2);
    memcpy(wav_buf + 34, &bits_per_sample, 2);
    memcpy(wav_buf + 36, "data", 4);
    memcpy(wav_buf + 40, &data_bytes, 4);

    xSemaphoreTake(capture_done_sem, 0);
    capture_pcm_dst = (int16_t *)(wav_buf + 44);
    capture_written = 0;
    capture_target = total_samples;
    capture_active = true;

    if (xSemaphoreTake(capture_done_sem, pdMS_TO_TICKS(ms + 2500)) != pdTRUE) {
        capture_active = false;
        capture_pcm_dst = NULL;
        free(wav_buf);
        xSemaphoreGive(capture_mutex);
        httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "Capture timeout");
        return ESP_FAIL;
    }

    capture_pcm_dst = NULL;
    httpd_resp_set_type(req, "audio/wav");
    esp_err_t send_rc = httpd_resp_send(req, (const char *)wav_buf, (ssize_t)total_bytes);
    free(wav_buf);
    xSemaphoreGive(capture_mutex);
    return send_rc;
}

static esp_err_t web_log_txt_handler(httpd_req_t *req) {
    httpd_resp_set_type(req, "text/plain; charset=utf-8");
    if (web_log_mutex && xSemaphoreTake(web_log_mutex, pdMS_TO_TICKS(100)) == pdTRUE) {
        httpd_resp_send(req, web_log_buf, web_log_len);
        xSemaphoreGive(web_log_mutex);
    } else {
        httpd_resp_sendstr(req, "busy");
    }
    return ESP_OK;
}

static esp_err_t web_ota_handler(httpd_req_t *req) {
    const esp_partition_t *update_partition = esp_ota_get_next_update_partition(NULL);
    if (!update_partition) {
        httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "No OTA partition");
        return ESP_FAIL;
    }
    if (req->content_len <= 0 || (size_t)req->content_len > update_partition->size) {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Invalid firmware size");
        return ESP_FAIL;
    }

    char *buf = (char *)malloc(4096);
    if (!buf) {
        httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "OOM");
        return ESP_FAIL;
    }

    car_stop_now(false);
    ota_in_progress = true;
    web_log("[OTA] Bat dau nap %d bytes vao %s...", req->content_len, update_partition->label);
    vTaskDelay(pdMS_TO_TICKS(150)); // Cho cac task SPI/Flash/Audio dung han truoc khi ghi Flash

    esp_ota_handle_t ota_handle = 0;
    esp_err_t err = esp_ota_begin(update_partition, OTA_WITH_SEQUENTIAL_WRITES, &ota_handle);
    if (err != ESP_OK) {
        free(buf);
        ota_in_progress = false;
        web_log("[OTA] esp_ota_begin loi: %s", esp_err_to_name(err));
        httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, esp_err_to_name(err));
        return ESP_FAIL;
    }

    int remaining = req->content_len;
    int received = 0;
    while (remaining > 0) {
        int to_read = (remaining > 4096) ? 4096 : remaining;
        int ret = httpd_req_recv(req, buf, to_read);
        if (ret == HTTPD_SOCK_ERR_TIMEOUT) {
            continue;
        }
        if (ret <= 0) {
            esp_ota_abort(ota_handle);
            free(buf);
            ota_in_progress = false;
            web_log("[OTA] Loi nhan du lieu mang (%d)", ret);
            httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "Receive error");
            return ESP_FAIL;
        }
        err = esp_ota_write(ota_handle, buf, (size_t)ret);
        if (err != ESP_OK) {
            esp_ota_abort(ota_handle);
            free(buf);
            ota_in_progress = false;
            web_log("[OTA] esp_ota_write loi: %s", esp_err_to_name(err));
            httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, esp_err_to_name(err));
            return ESP_FAIL;
        }
        remaining -= ret;
        received += ret;
        if ((received & 0xFFFF) < 4096) {
            vTaskDelay(1);
        }
    }
    free(buf);

    err = esp_ota_end(ota_handle);
    if (err != ESP_OK) {
        ota_in_progress = false;
        web_log("[OTA] esp_ota_end loi: %s", esp_err_to_name(err));
        httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, esp_err_to_name(err));
        return ESP_FAIL;
    }

    err = esp_ota_set_boot_partition(update_partition);
    if (err != ESP_OK) {
        ota_in_progress = false;
        web_log("[OTA] set_boot_partition loi: %s", esp_err_to_name(err));
        httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, esp_err_to_name(err));
        return ESP_FAIL;
    }

    web_log("[OTA] Thanh cong (%d bytes)! Khoi dong lai vao %s...", received, update_partition->label);
    httpd_resp_set_type(req, "text/plain; charset=utf-8");
    httpd_resp_sendstr(req, "OTA OK! Dang khoi dong lai ESP32-S3...\n");
    vTaskDelay(pdMS_TO_TICKS(600));
    esp_restart();
    return ESP_OK;
}

static void start_debug_web_server(void) {
    if (log_httpd) return;
    httpd_config_t cfg = HTTPD_DEFAULT_CONFIG();
    cfg.stack_size = 6144;
    cfg.max_uri_handlers = 10;
    cfg.recv_wait_timeout = 30;
    cfg.send_wait_timeout = 30;
    if (httpd_start(&log_httpd, &cfg) == ESP_OK) {
        httpd_uri_t u_root   = { .uri = "/",          .method = HTTP_GET,  .handler = web_root_handler };
        httpd_uri_t u_status = { .uri = "/status",    .method = HTTP_GET,  .handler = web_status_handler };
        httpd_uri_t u_log    = { .uri = "/log",       .method = HTTP_GET,  .handler = web_log_txt_handler };
        httpd_uri_t u_ota    = { .uri = "/ota",       .method = HTTP_POST, .handler = web_ota_handler };
        httpd_uri_t u_reconn = { .uri = "/reconnect", .method = HTTP_POST, .handler = web_reconnect_handler };
        httpd_uri_t u_diag   = { .uri = "/micdiag",   .method = HTTP_POST, .handler = web_micdiag_handler };
        httpd_uri_t u_cap    = { .uri = "/capture",   .method = HTTP_GET,  .handler = web_capture_handler };
        httpd_register_uri_handler(log_httpd, &u_root);
        httpd_register_uri_handler(log_httpd, &u_status);
        httpd_register_uri_handler(log_httpd, &u_log);
        httpd_register_uri_handler(log_httpd, &u_ota);
        httpd_register_uri_handler(log_httpd, &u_reconn);
        httpd_register_uri_handler(log_httpd, &u_diag);
        httpd_register_uri_handler(log_httpd, &u_cap);
        web_log("Web Debug & OTA san sang tai http://" OTA_AP_IP_STR "/ (WiFi: " OTA_AP_SSID ")");
    }
}

// ============================================================================
// WIFI AP+STA: PHAT "Bibot-OTA" (192.168.10.1) + KET NOI "HappyDuck"
// ============================================================================
static void wifi_reconnect_cb(TimerHandle_t xTimer) {
    // Khong goi esp_wifi_connect() trong Tmr Svc (stack nho) -> dat co cho display_task xu ly
    if (!ota_in_progress && !wifi_connected && ap_client_count == 0) {
        need_wifi_reconnect = true;
    }
}

static void wifi_event_handler(void *arg, esp_event_base_t base, int32_t id, void *data) {
    if (base == WIFI_EVENT && id == WIFI_EVENT_STA_START) {
        esp_wifi_connect();
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        wifi_connected = false;
        if (!ota_in_progress && ap_client_count == 0 && wifi_reconnect_timer) {
            xTimerChangePeriod(wifi_reconnect_timer, pdMS_TO_TICKS(4000), 0);
            xTimerStart(wifi_reconnect_timer, 0);
        }
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_AP_STACONNECTED) {
        wifi_event_ap_staconnected_t *ev = (wifi_event_ap_staconnected_t *)data;
        ap_client_count++;
        web_log("Thiet bi da vao WiFi " OTA_AP_SSID " (" MACSTR "), clients=%d", MAC2STR(ev->mac), ap_client_count);
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_AP_STADISCONNECTED) {
        wifi_event_ap_stadisconnected_t *ev = (wifi_event_ap_stadisconnected_t *)data;
        if (ap_client_count > 0) ap_client_count--;
        web_log("Thiet bi da ngat khoi " OTA_AP_SSID " (" MACSTR "), clients=%d", MAC2STR(ev->mac), ap_client_count);
        if (!wifi_connected && ap_client_count == 0 && !ota_in_progress) {
            need_wifi_reconnect = true;
        }
    } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        ip_event_got_ip_t *event = (ip_event_got_ip_t *)data;
        wifi_connected = true;
        need_wifi_reconnect = false;
        snprintf(esp_ip_str, sizeof(esp_ip_str), IPSTR, IP2STR(&event->ip_info.ip));
        web_log("DA KET NOI WIFI %s! IP STA: %s | Web OTA: http://%s/", CAR_WIFI_SSID, esp_ip_str, esp_ip_str);
        play_voice_clip(ready_pcm_start, ready_pcm_end);
    }
}

static void init_wifi(void) {
    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());

    esp_netif_t *ap_netif = esp_netif_create_default_wifi_ap();
    esp_netif_create_default_wifi_sta();

    // Dat subnet rieng 192.168.10.1/24 cho SoftAP "Bibot-OTA" de khong trung 192.168.4.1 cua UNO R4
    esp_netif_dhcps_stop(ap_netif);
    esp_netif_ip_info_t ap_ip = {0};
    esp_netif_set_ip4_addr(&ap_ip.ip,      192, 168, 10, 1);
    esp_netif_set_ip4_addr(&ap_ip.gw,      192, 168, 10, 1);
    esp_netif_set_ip4_addr(&ap_ip.netmask, 255, 255, 255, 0);
    ESP_ERROR_CHECK(esp_netif_set_ip_info(ap_netif, &ap_ip));
    ESP_ERROR_CHECK(esp_netif_dhcps_start(ap_netif));

    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&cfg));

    ESP_ERROR_CHECK(esp_event_handler_instance_register(WIFI_EVENT, ESP_EVENT_ANY_ID, &wifi_event_handler, NULL, NULL));
    ESP_ERROR_CHECK(esp_event_handler_instance_register(IP_EVENT, IP_EVENT_STA_GOT_IP, &wifi_event_handler, NULL, NULL));

    wifi_config_t sta_config = {0};
    strncpy((char *)sta_config.sta.ssid, CAR_WIFI_SSID, sizeof(sta_config.sta.ssid));
    strncpy((char *)sta_config.sta.password, CAR_WIFI_PASS, sizeof(sta_config.sta.password));
    sta_config.sta.threshold.authmode = WIFI_AUTH_WPA2_PSK;

    wifi_config_t ap_config = {0};
    strncpy((char *)ap_config.ap.ssid, OTA_AP_SSID, sizeof(ap_config.ap.ssid));
    ap_config.ap.ssid_len = strlen(OTA_AP_SSID);
    strncpy((char *)ap_config.ap.password, OTA_AP_PASS, sizeof(ap_config.ap.password));
    ap_config.ap.channel = 6;
    ap_config.ap.max_connection = 4;
    ap_config.ap.authmode = WIFI_AUTH_WPA2_PSK;

    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_APSTA));
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_AP, &ap_config));
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_STA, &sta_config));
    ESP_ERROR_CHECK(esp_wifi_start());
    esp_wifi_set_max_tx_power(56); // 14 dBm tranh tut ap Brownout
    esp_wifi_set_ps(WIFI_PS_NONE); // Tat ngu WiFi de giam do tre HTTP va tranh phy_track_pll_init
}

// ============================================================================
// KHOI TAO I2S MIC (INMP441) & LOA (MAX98357A)
// ============================================================================
static void init_audio_i2s(void) {
    i2s_chan_config_t rx_cfg = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_0, I2S_ROLE_MASTER);
    ESP_ERROR_CHECK(i2s_new_channel(&rx_cfg, NULL, &rx_chan));

    i2s_std_config_t rx_std_cfg = {
        .clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(16000),
        .slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_32BIT, I2S_SLOT_MODE_MONO),
        .gpio_cfg = {
            .mclk = I2S_GPIO_UNUSED,
            .bclk = MIC_I2S_SCK_PIN,
            .ws   = MIC_I2S_WS_PIN,
            .dout = I2S_GPIO_UNUSED,
            .din  = MIC_I2S_SD_PIN,
            .invert_flags = { .mclk_inv = false, .bclk_inv = false, .ws_inv = false },
        },
    };
    rx_std_cfg.slot_cfg.slot_mask = I2S_STD_SLOT_LEFT;
    ESP_ERROR_CHECK(i2s_channel_init_std_mode(rx_chan, &rx_std_cfg));
    // Bat pull-down yeu tren SD (GPIO 9) de neu day dut/tri-state se doc ra 0 thay vi nhieu treo 23016
    gpio_pulldown_en(MIC_I2S_SD_PIN);
    gpio_pullup_dis(MIC_I2S_SD_PIN);
    ESP_ERROR_CHECK(i2s_channel_enable(rx_chan));

    i2s_chan_config_t tx_cfg = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_1, I2S_ROLE_MASTER);
    ESP_ERROR_CHECK(i2s_new_channel(&tx_cfg, &tx_chan, NULL));

    i2s_std_config_t tx_std_cfg = {
        .clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(16000),
        .slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_MONO),
        .gpio_cfg = {
            .mclk = I2S_GPIO_UNUSED,
            .bclk = SPK_I2S_BCLK_PIN,
            .ws   = SPK_I2S_LRCK_PIN,
            .dout = SPK_I2S_DOUT_PIN,
            .din  = I2S_GPIO_UNUSED,
            .invert_flags = { .mclk_inv = false, .bclk_inv = false, .ws_inv = false },
        },
    };
    ESP_ERROR_CHECK(i2s_channel_init_std_mode(tx_chan, &tx_std_cfg));
}

static bool probe_mic_slot(i2s_std_slot_mask_t mask, const char *name, int *out_ac_rms) {
    if (!rx_chan) return false;
    i2s_std_slot_config_t slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_32BIT, I2S_SLOT_MODE_MONO);
    slot_cfg.slot_mask = mask;

    i2s_channel_disable(rx_chan);
    ESP_ERROR_CHECK(i2s_channel_reconfig_std_slot(rx_chan, &slot_cfg));
    gpio_pulldown_en(MIC_I2S_SD_PIN);
    gpio_pullup_dis(MIC_I2S_SD_PIN);
    ESP_ERROR_CHECK(i2s_channel_enable(rx_chan));

    int32_t *buf = (int32_t *)malloc(512 * sizeof(int32_t));
    if (!buf) return false;

    size_t br = 0;
    // Bo 2 khung warmup sau khi doi kenh
    i2s_channel_read(rx_chan, buf, 256 * sizeof(int32_t), &br, pdMS_TO_TICKS(200));
    i2s_channel_read(rx_chan, buf, 256 * sizeof(int32_t), &br, pdMS_TO_TICKS(200));
    esp_err_t rc = i2s_channel_read(rx_chan, buf, 512 * sizeof(int32_t), &br, pdMS_TO_TICKS(300));
    int n = (int)(br / sizeof(int32_t));
    if (rc != ESP_OK || n < 16) {
        web_log("[MIC %s] Doc I2S loi (%s, n=%d)", name, esp_err_to_name(rc), n);
        free(buf);
        return false;
    }

    int64_t sum32 = 0;
    int32_t min_v = buf[0], max_v = buf[0];
    for (int i = 0; i < n; i++) {
        sum32 += (int64_t)buf[i];
        if (buf[i] < min_v) min_v = buf[i];
        if (buf[i] > max_v) max_v = buf[i];
    }
    int64_t mean32 = sum32 / n;
    int64_t sum_sq = 0;
    for (int i = 0; i < n; i++) {
        int32_t s = (int32_t)((buf[i] - mean32) >> 12);
        if (s > 32767) s = 32767;
        if (s < -32768) s = -32768;
        sum_sq += (int64_t)s * s;
    }
    int ac_rms = (int)sqrtf((float)sum_sq / (float)n);
    if (out_ac_rms) *out_ac_rms = ac_rms;

    web_log("[MIC %s] raw=[%08lx %08lx %08lx %08lx] dc24=%ld ac_rms=%d",
            name,
            (unsigned long)(uint32_t)buf[0],
            (unsigned long)(uint32_t)buf[1],
            (unsigned long)(uint32_t)buf[2],
            (unsigned long)(uint32_t)buf[3],
            (long)(mean32 >> 8),
            ac_rms);

    bool alive = (min_v != max_v) && !((uint32_t)min_v == 0 && (uint32_t)max_v == 0) &&
                 !((uint32_t)min_v == 0xFFFFFFFFU && (uint32_t)max_v == 0xFFFFFFFFU);
    free(buf);
    return alive;
}

static void diagnose_and_select_mic_slot(void) {
    int rms_l = 0, rms_r = 0;
    bool ok_l = probe_mic_slot(I2S_STD_SLOT_LEFT,  "LEFT ", &rms_l);
    bool ok_r = probe_mic_slot(I2S_STD_SLOT_RIGHT, "RIGHT", &rms_r);

    i2s_std_slot_mask_t chosen = I2S_STD_SLOT_LEFT;
    if (ok_l && (!ok_r || rms_l > 0)) {
        chosen = I2S_STD_SLOT_LEFT;
        web_log("[MIC SELECT] Chon kenh LEFT (ac_rms=%d)", rms_l);
    } else if (ok_r) {
        chosen = I2S_STD_SLOT_RIGHT;
        web_log("[MIC SELECT] Tu dong chuyen sang kenh RIGHT (chan L/R dang o muc HIGH, ac_rms=%d)!", rms_r);
    } else {
        chosen = I2S_STD_SLOT_LEFT;
        web_log("CANH BAO PHAN CUNG: Mic INMP441 khong co tin hieu bien thien tren ca LEFT va RIGHT - kiem tra han SD(GPIO9), SCK(13), WS(14), VDD(3V3), GND!");
    }

    if (chosen != I2S_STD_SLOT_RIGHT) {
        i2s_std_slot_config_t slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_32BIT, I2S_SLOT_MODE_MONO);
        slot_cfg.slot_mask = chosen;
        i2s_channel_disable(rx_chan);
        ESP_ERROR_CHECK(i2s_channel_reconfig_std_slot(rx_chan, &slot_cfg));
        gpio_pulldown_en(MIC_I2S_SD_PIN);
        gpio_pullup_dis(MIC_I2S_SD_PIN);
        ESP_ERROR_CHECK(i2s_channel_enable(rx_chan));
    }
}

// ============================================================================
// XU LY LENH TIENG VIET + PHAT GIONG NOI TIENG VIET THAT
// ============================================================================
static void execute_voice_command(int cmd_id) {
    switch (cmd_id) {
        case CMD_FORWARD:
            web_log(">>> LENH: TIEN LEN!");
            set_face(FACE_HAPPY, CAR_DRIVE_MS);
            car_send_rpm(CAR_DRIVE_RPM, CAR_DRIVE_RPM, CAR_DRIVE_MS);
            play_voice_clip(forward_pcm_start, forward_pcm_end);
            break;
        case CMD_BACKWARD:
            web_log(">>> LENH: DI LUI!");
            set_face(FACE_SURPRISED, CAR_DRIVE_MS);
            car_send_rpm(-CAR_DRIVE_RPM, -CAR_DRIVE_RPM, CAR_DRIVE_MS);
            play_voice_clip(backward_pcm_start, backward_pcm_end);
            break;
        case CMD_TURN_LEFT:
            web_log(">>> LENH: RE TRAI!");
            set_face(FACE_LOOK_LEFT, CAR_TURN_MS + 500);
            car_send_rpm(CAR_TURN_RPM, -CAR_TURN_RPM, CAR_TURN_MS);
            play_voice_clip(left_pcm_start, left_pcm_end);
            break;
        case CMD_TURN_RIGHT:
            web_log(">>> LENH: RE PHAI!");
            set_face(FACE_LOOK_RIGHT, CAR_TURN_MS + 500);
            car_send_rpm(-CAR_TURN_RPM, CAR_TURN_RPM, CAR_TURN_MS);
            play_voice_clip(right_pcm_start, right_pcm_end);
            break;
        case CMD_STOP:
            web_log(">>> LENH: DUNG LAI!");
            set_face(FACE_STOP, 1500);
            car_stop_now(false);
            play_voice_clip(stop_pcm_start, stop_pcm_end);
            break;
        case CMD_SHAKE_HEAD:
            web_log(">>> LENH: LAC DAU!");
            set_face(FACE_HAPPY, 2000);
            neck_send_cmd(1, 0);
            play_voice_clip(shake_pcm_start, shake_pcm_end);
            break;
        case CMD_LOOK_LEFT:
            web_log(">>> LENH: QUAY DAU TRAI!");
            set_face(FACE_LOOK_LEFT, 2500);
            neck_send_cmd(0, -60);
            play_voice_clip(left_pcm_start, left_pcm_end);
            break;
        case CMD_LOOK_RIGHT:
            web_log(">>> LENH: QUAY DAU PHAI!");
            set_face(FACE_LOOK_RIGHT, 2500);
            neck_send_cmd(0, 60);
            play_voice_clip(right_pcm_start, right_pcm_end);
            break;
        case CMD_LOOK_CENTER:
            web_log(">>> LENH: NHIN THANG!");
            set_face((voice_state == VOICE_STATE_AWAKE) ? FACE_LISTENING : FACE_IDLE, 0);
            neck_send_cmd(0, 0);
            break;
        default:
            break;
    }
}

// ============================================================================
// TASK NHAN DIEN LENH OFFLINE 24/7 (TINYML FULL-INTEGER INT8 KWS)
// ============================================================================
static int kws_class_name_to_cmd_id(const char *name) {
    if (!name) return 0;
    if (strcmp(name, "hey_bibot") == 0) return CMD_WAKE;
    if (strcmp(name, "tien_len") == 0)  return CMD_FORWARD;
    if (strcmp(name, "lui_lai") == 0)   return CMD_BACKWARD;
    if (strcmp(name, "re_trai") == 0)   return CMD_TURN_LEFT;
    if (strcmp(name, "re_phai") == 0)   return CMD_TURN_RIGHT;
    if (strcmp(name, "dung_lai") == 0)  return CMD_STOP;
    if (strcmp(name, "lac_dau") == 0)   return CMD_SHAKE_HEAD;
    if (strcmp(name, "nhin_trai") == 0) return CMD_LOOK_LEFT;
    if (strcmp(name, "nhin_phai") == 0) return CMD_LOOK_RIGHT;
    return 0;
}

static void voice_sr_task(void *arg) {
    kws_engine_t *kws = (kws_engine_t *)heap_caps_malloc(sizeof(kws_engine_t), MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    if (!kws) kws = (kws_engine_t *)malloc(sizeof(kws_engine_t));
    if (!kws) {
        web_log("LOI: Khong du RAM cap phat kws_engine_t (%u B)!", (unsigned)sizeof(kws_engine_t));
        vTaskDelete(NULL);
        return;
    }
    kws_engine_init(kws);

    const int chunk_size = KWS_HOP_LEN; // 320 mau = 20ms @ 16kHz
    int32_t *raw32 = (int32_t *)malloc(chunk_size * sizeof(int32_t));
    int16_t *pcm16 = (int16_t *)malloc(chunk_size * sizeof(int16_t));
    if (!raw32 || !pcm16) {
        web_log("LOI: Khong du RAM cho buffer mic (chunk=%d)!", chunk_size);
        free(raw32);
        free(pcm16);
        free(kws);
        vTaskDelete(NULL);
        return;
    }

    TickType_t last_cmd_tick = 0;
    int64_t dc_acc = 0;
    bool dc_init = false;
    int frame_stride_cnt = 0;
    int prev_cand_cmd = 0;
    int prev_cand_cnt = 0;
    float prev_cand_conf_sum = 0.0f;
    int64_t last_cand_log_us = 0;

    int noise_idx = -1;
    int unknown_idx = -1;
    int num_cls = kws_engine_num_classes();
    for (int i = 0; i < num_cls; i++) {
        const char *cname = kws_engine_class_to_name(i);
        if (cname) {
            if (strcmp(cname, "noise") == 0) noise_idx = i;
            else if (strcmp(cname, "unknown") == 0) unknown_idx = i;
        }
    }

    diagnose_and_select_mic_slot();
    web_log("TinyML Full-INT8 KWS san sang (%d lop, Flash=%d B, wake=%dw>=%.2f, cmd=%dw>=%.2f, gate=%d/%d)",
            kws_engine_num_classes(), kws_engine_flash_bytes(),
            KWS_WAKE_REQUIRED_WINS, KWS_CONF_WAKE, KWS_CMD_REQUIRED_WINS, KWS_CONF_DRIVE,
            NOISE_GATE_RMS, WAKE_NOISE_GATE_RMS);

    while (1) {
        if (ota_in_progress) {
            kws_engine_reset(kws);
            frame_stride_cnt = 0;
            prev_cand_cmd = 0;
            prev_cand_cnt = 0;
            prev_cand_conf_sum = 0.0f;
            vTaskDelay(pdMS_TO_TICKS(100));
            continue;
        }
        if (need_mic_diag) {
            need_mic_diag = false;
            diagnose_and_select_mic_slot();
            dc_init = false;
            kws_engine_reset(kws);
            frame_stride_cnt = 0;
            prev_cand_cmd = 0;
            prev_cand_cnt = 0;
            prev_cand_conf_sum = 0.0f;
        }
        size_t bytes_read = 0;
        if (i2s_channel_read(rx_chan, raw32, chunk_size * sizeof(int32_t), &bytes_read, portMAX_DELAY) != ESP_OK ||
            bytes_read < (size_t)(chunk_size * sizeof(int32_t))) {
            continue;
        }

        // Neu loa dang phat giong noi phan hoi thi bo qua mic de khong tu nghe lai minh
        // Dong thoi gia han cua so nghe de dem nguoc bat dau sau khi loa noi xong
        if (is_speaking) {
            if (voice_state == VOICE_STATE_AWAKE) {
                wake_expire_tick = xTaskGetTickCount() + pdMS_TO_TICKS(WAKE_WINDOW_MS);
            }
            live_mic_rms = 0;
            kws_engine_reset(kws);
            frame_stride_cnt = 0;
            prev_cand_cmd = 0;
            prev_cand_cnt = 0;
            prev_cand_conf_sum = 0.0f;
            continue;
        }

        if (voice_state == VOICE_STATE_AWAKE && tick_reached(xTaskGetTickCount(), wake_expire_tick)) {
            voice_state = VOICE_STATE_SLEEP;
            web_log("[WAKE TIMEOUT] Het %ds -> tro ve SLEEP (noi 'Hey Bibot' de danh thuc)", WAKE_WINDOW_MS / 1000);
        }

        if (!dc_init) {
            dc_acc = (int64_t)raw32[0];
            dc_init = true;
        }
        int64_t sum_sq = 0;
        for (int i = 0; i < chunk_size; i++) {
            // Loc thanh phan DC 32-bit truoc khi dich bit de tranh bao hoa 23016
            dc_acc += ((int64_t)raw32[i] - dc_acc) >> 8;
            int32_t sample = (int32_t)(((int64_t)raw32[i] - dc_acc) >> 12);
            if (sample > 32767) sample = 32767;
            if (sample < -32768) sample = -32768;
            pcm16[i] = (int16_t)sample;
            sum_sq += (int64_t)sample * sample;
        }

        int rms = (int)sqrtf((float)sum_sq / (float)chunk_size);
        live_mic_rms = rms;

        // Thu mau dataset WAV 16kHz tho (chua qua NOISE_GATE_RMS) cho HTTP GET /capture
        if (capture_active && capture_pcm_dst != NULL) {
            int rem = capture_target - capture_written;
            int take = (chunk_size < rem) ? chunk_size : rem;
            if (take > 0) {
                memcpy(capture_pcm_dst + capture_written, pcm16, (size_t)take * sizeof(int16_t));
                capture_written += take;
            }
            if (capture_written >= capture_target) {
                capture_active = false;
                xSemaphoreGive(capture_done_sem);
            }
            kws_engine_reset(kws);
            frame_stride_cnt = 0;
            prev_cand_cmd = 0;
            prev_cand_cnt = 0;
            prev_cand_conf_sum = 0.0f;
            continue;
        }

        // Day khung am thanh tho (da loc DC, KHONG xoa ve 0) vao cua so truot KWS
        kws_engine_push_frame(kws, pcm16, rms);
        frame_stride_cnt++;

        if (kws_engine_ready(kws) && frame_stride_cnt >= KWS_INFER_STRIDE_FRAMES) {
            frame_stride_cnt = 0;
            int peak_rms = kws_engine_window_peak_rms(kws);
            int active_frames = kws_engine_window_active_frames(kws, ACTIVE_FRAME_RMS);
            if (peak_rms < NOISE_GATE_RMS || active_frames < MIN_ACTIVE_FRAMES) {
                prev_cand_cmd = 0;
                prev_cand_cnt = 0;
                prev_cand_conf_sum = 0.0f;
                continue;
            }

            kws_result_t res;
            if (!kws_engine_infer(kws, &res)) {
                continue;
            }

            float second_best_prob = 0.0f;
            int second_best_idx = -1;
            for (int i = 0; i < num_cls; i++) {
                if (i != res.best_class && res.probs[i] > second_best_prob) {
                    second_best_prob = res.probs[i];
                    second_best_idx = i;
                }
            }
            float margin = res.confidence - second_best_prob;
            float neg_prob_sum = 0.0f;
            if (noise_idx >= 0 && noise_idx < num_cls) neg_prob_sum += res.probs[noise_idx];
            if (unknown_idx >= 0 && unknown_idx < num_cls) neg_prob_sum += res.probs[unknown_idx];

            int cmd_id = kws_class_name_to_cmd_id(res.best_name);
            int64_t now_us = esp_timer_get_time();
            if (cmd_id != 0 && res.confidence >= 0.55f && (now_us - last_cand_log_us) >= 600000LL) {
                last_cand_log_us = now_us;
                web_log("[KWS_CAND] %s(%.2f) 2nd=%s(%.2f) neg=%.2f m=%.2f peak=%d act=%d",
                        res.best_name ? res.best_name : "?", res.confidence,
                        (second_best_idx >= 0) ? kws_engine_class_to_name(second_best_idx) : "?", second_best_prob,
                        neg_prob_sum, margin, peak_rms, active_frames);
            }

            if (cmd_id == 0) {
                prev_cand_cmd = 0;
                prev_cand_cnt = 0;
                prev_cand_conf_sum = 0.0f;
                continue; // "noise" hoac "unknown"
            }

            float req_conf = (cmd_id == CMD_WAKE) ? KWS_CONF_WAKE :
                             ((cmd_id == CMD_STOP) ? KWS_CONF_STOP : KWS_CONF_DRIVE);
            float req_margin = (cmd_id == CMD_WAKE) ? KWS_WAKE_MIN_MARGIN : KWS_CMD_MIN_MARGIN;
            int req_peak = (cmd_id == CMD_WAKE) ? WAKE_NOISE_GATE_RMS : NOISE_GATE_RMS;
            int req_wins = (cmd_id == CMD_WAKE) ? KWS_WAKE_REQUIRED_WINS : KWS_CMD_REQUIRED_WINS;

            if (peak_rms < req_peak || res.confidence < req_conf ||
                margin < req_margin || neg_prob_sum > KWS_MAX_NEG_PROB_SUM) {
                prev_cand_cmd = 0;
                prev_cand_cnt = 0;
                prev_cand_conf_sum = 0.0f;
                continue;
            }

            if (prev_cand_cmd == cmd_id) {
                prev_cand_cnt++;
                prev_cand_conf_sum += res.confidence;
            } else {
                prev_cand_cmd = cmd_id;
                prev_cand_cnt = 1;
                prev_cand_conf_sum = res.confidence;
            }

            if (prev_cand_cnt < req_wins) {
                continue;
            }

            float avg_conf = prev_cand_conf_sum / (float)prev_cand_cnt;
            prev_cand_cmd = 0;
            prev_cand_cnt = 0;
            prev_cand_conf_sum = 0.0f;

            TickType_t now = xTaskGetTickCount();
            detect_flash_until = now + pdMS_TO_TICKS(400);

            if (cmd_id == CMD_WAKE) {
                voice_state = VOICE_STATE_AWAKE;
                wake_expire_tick = now + pdMS_TO_TICKS(WAKE_WINDOW_MS);
                last_cmd_tick = now;
                set_face(FACE_LISTENING, 0);
                play_voice_clip(wake_pcm_start, wake_pcm_end);
                web_log(">>> [WAKE] HEY BIBOT! (conf=%.2f, infer=%.1fms, peak_rms=%d, act=%d) -> AWAKE %ds",
                        avg_conf, (float)res.infer_us / 1000.0f, peak_rms, active_frames, WAKE_WINDOW_MS / 1000);
                kws_engine_reset(kws);
            } else if (voice_state == VOICE_STATE_SLEEP) {
                // Khi dang ngu: van cho phep phanh khan cap DUNG LAI sau 2 cua so neu xe dang chay
                if (cmd_id == CMD_STOP && car_is_moving) {
                    web_log(">>> [EMERGENCY STOP] '%s' (conf=%.2f, infer=%.1fms, peak_rms=%d) -> Dung khan!",
                            res.best_name, avg_conf, (float)res.infer_us / 1000.0f, peak_rms);
                    last_cmd_tick = now;
                    execute_voice_command(CMD_STOP);
                    kws_engine_reset(kws);
                } else {
                    web_log("[SLEEP - BO QUA] '%s' (id=%d, conf=%.2f, peak_rms=%d)",
                            res.best_name, cmd_id, avg_conf, peak_rms);
                }
            } else {
                bool is_stop = (cmd_id == CMD_STOP);
                bool in_cooldown = (!is_stop) && ((now - last_cmd_tick) < pdMS_TO_TICKS(CMD_COOLDOWN_MS));

                if (!in_cooldown) {
                    web_log(">>> [AWAKE] LENH: '%s' (id=%d, conf=%.2f, infer=%.1fms, peak_rms=%d, act=%d)",
                            res.best_name, cmd_id, avg_conf, (float)res.infer_us / 1000.0f, peak_rms, active_frames);
                    last_cmd_tick = now;
                    wake_expire_tick = now + pdMS_TO_TICKS(WAKE_WINDOW_MS);
                    execute_voice_command(cmd_id);
                    kws_engine_reset(kws);
                } else {
                    web_log("[COOLDOWN] Bo qua '%s' (id=%d, conf=%.2f, peak_rms=%d)",
                            res.best_name, cmd_id, avg_conf, peak_rms);
                }
            }
        }
    }
}

void app_main(void) {
    esp_err_t ret = nvs_flash_init();
    if (ret == ESP_ERR_NVS_NO_FREE_PAGES || ret == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        ESP_ERROR_CHECK(nvs_flash_init());
    }

    gpio_config_t neck_cfg = {
        .pin_bit_mask = (1ULL << NECK_EN_PIN) | (1ULL << NECK_STEP_PIN) | (1ULL << NECK_DIR_PIN),
        .mode = GPIO_MODE_OUTPUT,
        .pull_up_en = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    gpio_config(&neck_cfg);
    gpio_set_level(NECK_EN_PIN, 1); // Mac dinh tat dong co co khi dung yen de nhuong dong cho 2 banh xe

    web_log_mutex = xSemaphoreCreateMutex();
    capture_mutex = xSemaphoreCreateMutex();
    capture_done_sem = xSemaphoreCreateBinary();
    http_queue  = xQueueCreate(8, sizeof(http_cmd_t));
    neck_queue  = xQueueCreate(8, sizeof(neck_cmd_t));
    audio_queue = xQueueCreate(4, sizeof(pcm_clip_t));
    car_stop_timer = xTimerCreate("car_stop", pdMS_TO_TICKS(CAR_DRIVE_MS), pdFALSE, NULL, car_stop_timer_cb);
    wifi_reconnect_timer = xTimerCreate("wifi_reconn", pdMS_TO_TICKS(4000), pdFALSE, NULL, wifi_reconnect_cb);

    init_display_lcd();
    init_audio_i2s();
    init_wifi();
    start_debug_web_server();

    xTaskCreatePinnedToCore(display_task,     "display_task", 4096, NULL, 3, NULL, 0);
    xTaskCreatePinnedToCore(audio_play_task,  "audio_play",   4096, NULL, 5, NULL, 0);
    xTaskCreatePinnedToCore(http_worker_task, "http_worker",  4096, NULL, 5, NULL, 0);
    xTaskCreatePinnedToCore(neck_worker_task, "neck_worker",  3072, NULL, 4, NULL, 0);
    xTaskCreatePinnedToCore(voice_sr_task,    "voice_sr",     8192, NULL, 6, NULL, 1);

    // Xac nhan firmware moi hop le de chong rollback khi dung OTA
    esp_ota_mark_app_valid_cancel_rollback();
    const esp_partition_t *running = esp_ota_get_running_partition();

    // Phat chime khoi dong 1 lan de xac nhan loa va audio_play_task hoat dong ngay
    play_voice_clip(wake_pcm_start, wake_pcm_end);
    web_log("Bibot Offline da khoi dong xong! Slot=%s", running ? running->label : "?");
}
