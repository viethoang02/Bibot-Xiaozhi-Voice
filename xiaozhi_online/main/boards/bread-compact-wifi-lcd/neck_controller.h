#ifndef __NECK_CONTROLLER_H__
#define __NECK_CONTROLLER_H__

#include <cstdint>
#include <cstdio>
#include <cmath>
#include <algorithm>
#include <mutex>
#include <string>
#include <driver/gpio.h>
#include <driver/gptimer.h>
#include <hal/gpio_ll.h>
#include <soc/gpio_struct.h>
#include <esp_log.h>
#include <esp_rom_sys.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <freertos/queue.h>
#include <freertos/semphr.h>

#include "mcp_server.h"
#include "settings.h"

// ============================================================================
// BANG THONG SO CAN CHINH CO XOAY (Sua truc tiep tai day, Web :8080 hoac AI)
// ============================================================================
#define NECK_DEFAULT_STEPS_PER_REV  3200   // TMC2209 vi buoc 1/16 = 3200 buoc/vong (khop phan cung Bibot)
#define NECK_DEFAULT_SHAKE_ANGLE    35     // Bien do lac dau (do) sang moi ben (+/-)
#define NECK_DEFAULT_SPEED_US       600    // Chu ky xung (us): cang NHO quay cang NHANH (80..4000)
#define NECK_MIN_ANGLE              -170   // Gioi han quay trai an toan (tranh xoan day)
#define NECK_MAX_ANGLE              170    // Gioi han quay phai an toan (tranh xoan day)
#define NECK_INVERT_DIR             false  // Doi thanh true neu bi nguoc chieu trai/phai
#define NECK_HOLD_TORQUE            false  // false = tha long EN khi dung yen de tiet kiem pin
// ============================================================================

class NeckController {
private:
    static constexpr const char* TAG = "NeckController";

    enum CommandType {
        CMD_MOVE_TO_ANGLE,
        CMD_TURN_RELATIVE,
        CMD_SHAKE_HEAD,
        CMD_SET_ZERO,
    };

    struct NeckCommand {
        CommandType type;
        int angle;
    };

    struct StepMotionState {
        volatile int32_t total_steps = 0;
        volatile int32_t step_index = 0;
        volatile int32_t ramp_steps = 0;
        volatile uint32_t min_delay_us = NECK_DEFAULT_SPEED_US;
        volatile uint32_t max_delay_us = 1400;
        volatile uint32_t v_min = 0;
        volatile uint32_t v_max = 0;
    };

    gpio_num_t en_pin_;
    gpio_num_t step_pin_;
    gpio_num_t dir_pin_;

    mutable std::mutex cfg_mutex_;
    int current_angle_ = 0;
    int steps_per_rev_ = NECK_DEFAULT_STEPS_PER_REV;
    int shake_angle_ = NECK_DEFAULT_SHAKE_ANGLE;
    int speed_us_ = NECK_DEFAULT_SPEED_US;
    bool invert_dir_ = NECK_INVERT_DIR;
    std::string last_cmd_ = "Chua quay";

    QueueHandle_t cmd_queue_ = nullptr;
    SemaphoreHandle_t move_done_sem_ = nullptr;
    gptimer_handle_t step_timer_ = nullptr;
    StepMotionState motion_;

    static uint32_t ComputeStepDelayUs(int32_t step_idx, int32_t total_steps,
                                       int32_t ramp_steps, uint32_t min_delay_us,
                                       uint32_t max_delay_us, uint32_t v_min,
                                       uint32_t v_max) {
        if (ramp_steps <= 0 || max_delay_us <= min_delay_us || v_max <= v_min) {
            return min_delay_us;
        }
        int32_t dist_from_end = total_steps - 1 - step_idx;
        int32_t ramp_idx = (step_idx < dist_from_end) ? step_idx : dist_from_end;
        if (ramp_idx < 0) {
            ramp_idx = 0;
        }
        if (ramp_idx >= ramp_steps) {
            return min_delay_us;
        }
        uint64_t u = (static_cast<uint64_t>(ramp_idx) * 1024ULL) / static_cast<uint64_t>(ramp_steps);
        uint64_t s = (u * u * (3072ULL - 2ULL * u)) >> 20;
        uint32_t v = v_min + static_cast<uint32_t>((static_cast<uint64_t>(v_max - v_min) * s) >> 10);
        uint32_t delay_us = (v > 0U) ? (1000000U / v) : max_delay_us;
        return std::clamp<uint32_t>(delay_us, min_delay_us, max_delay_us);
    }

    static bool OnStepTimerAlarm(gptimer_handle_t timer, const gptimer_alarm_event_data_t* edata, void* user_ctx) {
        auto* self = static_cast<NeckController*>(user_ctx);
        StepMotionState& m = self->motion_;

        int32_t idx = m.step_index;
        int32_t total = m.total_steps;
        if (idx >= total) {
            gptimer_stop(timer);
            BaseType_t high_task_awoken = pdFALSE;
            xSemaphoreGiveFromISR(self->move_done_sem_, &high_task_awoken);
            return high_task_awoken == pdTRUE;
        }

        // Xung STEP HIGH 5us chuan TMC2209 (giong ban test xiaozhi-neck-c3, 1 ngat/buoc)
        gpio_ll_set_level(&GPIO, static_cast<uint32_t>(self->step_pin_), 1U);
        esp_rom_delay_us(5);
        gpio_ll_set_level(&GPIO, static_cast<uint32_t>(self->step_pin_), 0U);

        uint32_t delay_us = ComputeStepDelayUs(idx, total, m.ramp_steps,
                                               m.min_delay_us, m.max_delay_us,
                                               m.v_min, m.v_max);
        if (delay_us < 80U) {
            delay_us = 80U;
        }
        m.step_index = idx + 1;

        uint64_t target = edata->alarm_value + static_cast<uint64_t>(delay_us);
        if (target <= edata->count_value + 25ULL) {
            target = edata->count_value + 25ULL;
        }
        gptimer_alarm_config_t next_alarm = {};
        next_alarm.alarm_count = target;
        gptimer_set_alarm_action(timer, &next_alarm);
        return false;
    }

    void LoadConfig() {
        Settings settings("neck", false);
        std::lock_guard<std::mutex> lock(cfg_mutex_);
        steps_per_rev_ = std::clamp((int)settings.GetInt("steps_rev", NECK_DEFAULT_STEPS_PER_REV), 200, 51200);
        shake_angle_ = std::clamp((int)settings.GetInt("shake_ang", NECK_DEFAULT_SHAKE_ANGLE), 10, 90);
        speed_us_ = std::clamp((int)settings.GetInt("speed_us", NECK_DEFAULT_SPEED_US), 80, 4000);
        invert_dir_ = settings.GetInt("inv_dir", NECK_INVERT_DIR ? 1 : 0) != 0;
        ESP_LOGI(TAG, "Loaded neck config: steps_per_rev=%d, shake_angle=%d, speed_us=%d, invert_dir=%d",
                 steps_per_rev_, shake_angle_, speed_us_, invert_dir_ ? 1 : 0);
    }

    void SaveConfigLocked() {
        Settings settings("neck", true);
        settings.SetInt("steps_rev", steps_per_rev_);
        settings.SetInt("shake_ang", shake_angle_);
        settings.SetInt("speed_us", speed_us_);
        settings.SetInt("inv_dir", invert_dir_ ? 1 : 0);
    }

    void RotateRelative(float degrees, int min_delay_us, int max_delay_us) {
        int spr;
        bool inv;
        {
            std::lock_guard<std::mutex> lock(cfg_mutex_);
            spr = steps_per_rev_;
            inv = invert_dir_;
        }

        long total_steps = lroundf(fabsf(degrees) * spr / 360.0f);
        if (total_steps <= 0) return;

        bool dir = (degrees > 0);
        if (inv) dir = !dir;

        gpio_set_level(step_pin_, 0);
        gpio_set_level(dir_pin_, dir ? 1 : 0);
        esp_rom_delay_us(20);
        gpio_set_level(en_pin_, 0); // Active LOW
        vTaskDelay(pdMS_TO_TICKS(5));

        int dir_readback = gpio_get_level(dir_pin_);
        int en_readback = gpio_get_level(en_pin_);

        min_delay_us = std::max(80, min_delay_us);
        max_delay_us = std::max(min_delay_us, max_delay_us);

        {
            char info[128];
            snprintf(info, sizeof(info), "deg=%+.0f steps=%ld DIR=%d(pin12=%d,EN=%d) %d..%dus",
                     degrees, total_steps, dir ? 1 : 0, dir_readback, en_readback, min_delay_us, max_delay_us);
            std::lock_guard<std::mutex> lock(cfg_mutex_);
            last_cmd_ = info;
        }

        uint32_t u_min_delay = static_cast<uint32_t>(min_delay_us);
        uint32_t u_max_delay = static_cast<uint32_t>(max_delay_us);
        uint32_t v_min = std::max<uint32_t>(1U, 1000000U / u_max_delay);
        uint32_t v_max = std::max<uint32_t>(v_min, 1000000U / u_min_delay);
        int32_t ramp_steps = std::clamp<int32_t>(spr / 24, 60, 320);

        if (step_timer_ && move_done_sem_) {
            motion_.total_steps = static_cast<int32_t>(total_steps);
            motion_.step_index = 0;
            motion_.ramp_steps = ramp_steps;
            motion_.min_delay_us = u_min_delay;
            motion_.max_delay_us = u_max_delay;
            motion_.v_min = v_min;
            motion_.v_max = v_max;

            xSemaphoreTake(move_done_sem_, 0);

            esp_err_t err = gptimer_enable(step_timer_);
            if (err == ESP_OK) {
                gptimer_set_raw_count(step_timer_, 0);
                gptimer_alarm_config_t alarm_config = {};
                alarm_config.alarm_count = 50;
                gptimer_set_alarm_action(step_timer_, &alarm_config);

                err = gptimer_start(step_timer_);
                if (err == ESP_OK) {
                    uint32_t timeout_ms = static_cast<uint32_t>(
                        (static_cast<uint64_t>(total_steps) * static_cast<uint64_t>(u_max_delay)) / 1000ULL + 3000ULL);
                    BaseType_t took = xSemaphoreTake(move_done_sem_, pdMS_TO_TICKS(timeout_ms));
                    if (took != pdTRUE) {
                        gptimer_stop(step_timer_);
                        ESP_LOGW(TAG, "Neck step timer timeout after %lu ms", (unsigned long)timeout_ms);
                    }
                } else {
                    ESP_LOGE(TAG, "Failed to start step timer: %s", esp_err_to_name(err));
                }

                gptimer_set_alarm_action(step_timer_, nullptr);
                gptimer_disable(step_timer_);
            } else {
                ESP_LOGE(TAG, "Failed to enable step timer: %s", esp_err_to_name(err));
            }
            gpio_set_level(step_pin_, 0);
            return;
        }

        // Fallback software loop chi dung neu khoi tao gptimer that bai
        for (long i = 0; i < total_steps; i++) {
            uint32_t step_delay = ComputeStepDelayUs(static_cast<int32_t>(i),
                                                     static_cast<int32_t>(total_steps),
                                                     ramp_steps,
                                                     u_min_delay, u_max_delay,
                                                     v_min, v_max);
            gpio_set_level(step_pin_, 1);
            esp_rom_delay_us(5);
            gpio_set_level(step_pin_, 0);
            esp_rom_delay_us(step_delay);
            if ((i % 100) == 0) {
                taskYIELD();
            }
        }
    }

    void MoveToAngleInternal(int target_angle) {
        target_angle = std::clamp(target_angle, NECK_MIN_ANGLE, NECK_MAX_ANGLE);
        int cur_ang, spr, spd;
        {
            std::lock_guard<std::mutex> lock(cfg_mutex_);
            cur_ang = current_angle_;
            spr = steps_per_rev_;
            spd = speed_us_;
        }
        int delta = target_angle - cur_ang;
        if (delta == 0) return;

        ESP_LOGI(TAG, "Quay co tu %d -> %d do (delta=%+d, steps/rev=%d, speed=%dus)",
                 cur_ang, target_angle, delta, spr, spd);
        // Tang toc gon 1.75x -> 1.0x (vd 1400 -> 800us), tranh bo qua vung khac tu < 600Hz
        int start_delay = std::max(spd + 150, (spd * 7) / 4);
        RotateRelative(static_cast<float>(delta), spd, start_delay);

        {
            std::lock_guard<std::mutex> lock(cfg_mutex_);
            current_angle_ = target_angle;
        }

        vTaskDelay(pdMS_TO_TICKS(120));
        if (!NECK_HOLD_TORQUE) {
            gpio_set_level(en_pin_, 1);
        }
    }

    void ShakeHeadInternal() {
        int saved_angle, sh_ang, spd;
        {
            std::lock_guard<std::mutex> lock(cfg_mutex_);
            saved_angle = current_angle_;
            sh_ang = shake_angle_;
            spd = speed_us_;
        }
        ESP_LOGI(TAG, "Lac dau +/-%d do...", sh_ang);
        int left_angle = std::clamp(saved_angle - sh_ang, NECK_MIN_ANGLE, NECK_MAX_ANGLE);
        int right_angle = std::clamp(saved_angle + sh_ang, NECK_MIN_ANGLE, NECK_MAX_ANGLE);

        int shake_speed = std::max(80, spd);
        int shake_max = std::max(shake_speed + 120, (shake_speed * 3) / 2);

        int cur = saved_angle;
        RotateRelative(static_cast<float>(left_angle - cur), shake_speed, shake_max);
        cur = left_angle;
        { std::lock_guard<std::mutex> lock(cfg_mutex_); current_angle_ = cur; }
        vTaskDelay(pdMS_TO_TICKS(35));

        RotateRelative(static_cast<float>(right_angle - cur), shake_speed, shake_max);
        cur = right_angle;
        { std::lock_guard<std::mutex> lock(cfg_mutex_); current_angle_ = cur; }
        vTaskDelay(pdMS_TO_TICKS(35));

        RotateRelative(static_cast<float>(left_angle - cur), shake_speed, shake_max);
        cur = left_angle;
        { std::lock_guard<std::mutex> lock(cfg_mutex_); current_angle_ = cur; }
        vTaskDelay(pdMS_TO_TICKS(35));

        RotateRelative(static_cast<float>(saved_angle - cur), shake_speed, shake_max);
        { std::lock_guard<std::mutex> lock(cfg_mutex_); current_angle_ = saved_angle; }

        vTaskDelay(pdMS_TO_TICKS(120));
        if (!NECK_HOLD_TORQUE) {
            gpio_set_level(en_pin_, 1);
        }
    }

    static void MotorTask(void* arg) {
        auto* self = static_cast<NeckController*>(arg);
        NeckCommand cmd;
        while (true) {
            if (xQueueReceive(self->cmd_queue_, &cmd, portMAX_DELAY) == pdTRUE) {
                if (cmd.type == CMD_MOVE_TO_ANGLE) {
                    self->MoveToAngleInternal(cmd.angle);
                } else if (cmd.type == CMD_TURN_RELATIVE) {
                    int base_angle;
                    {
                        std::lock_guard<std::mutex> lock(self->cfg_mutex_);
                        base_angle = self->current_angle_;
                    }
                    int target = std::clamp(base_angle + cmd.angle, NECK_MIN_ANGLE, NECK_MAX_ANGLE);
                    self->MoveToAngleInternal(target);
                } else if (cmd.type == CMD_SHAKE_HEAD) {
                    self->ShakeHeadInternal();
                } else if (cmd.type == CMD_SET_ZERO) {
                    std::lock_guard<std::mutex> lock(self->cfg_mutex_);
                    self->current_angle_ = 0;
                    self->last_cmd_ = "Dat moc 0 do";
                }
            }
        }
    }

public:
    NeckController(gpio_num_t en_pin, gpio_num_t step_pin, gpio_num_t dir_pin)
        : en_pin_(en_pin), step_pin_(step_pin), dir_pin_(dir_pin) {
        gpio_config_t io_conf = {
            .pin_bit_mask = (1ULL << en_pin_) | (1ULL << step_pin_) | (1ULL << dir_pin_),
            .mode = GPIO_MODE_INPUT_OUTPUT,
            .pull_up_en = GPIO_PULLUP_DISABLE,
            .pull_down_en = GPIO_PULLDOWN_DISABLE,
            .intr_type = GPIO_INTR_DISABLE,
        };
        gpio_config(&io_conf);
        gpio_set_level(en_pin_, 1);
        gpio_set_level(step_pin_, 0);
        gpio_set_level(dir_pin_, 0);

        LoadConfig();

        move_done_sem_ = xSemaphoreCreateBinary();
        gptimer_config_t timer_config = {};
        timer_config.clk_src = GPTIMER_CLK_SRC_DEFAULT;
        timer_config.direction = GPTIMER_COUNT_UP;
        timer_config.resolution_hz = 1000000;
        if (gptimer_new_timer(&timer_config, &step_timer_) == ESP_OK) {
            gptimer_event_callbacks_t cbs = {};
            cbs.on_alarm = OnStepTimerAlarm;
            if (gptimer_register_event_callbacks(step_timer_, &cbs, this) != ESP_OK) {
                gptimer_del_timer(step_timer_);
                step_timer_ = nullptr;
                ESP_LOGW(TAG, "Failed to register gptimer callback, fallback to software loop");
            }
        } else {
            step_timer_ = nullptr;
            ESP_LOGW(TAG, "Failed to create gptimer, fallback to software loop");
        }

        cmd_queue_ = xQueueCreate(8, sizeof(NeckCommand));
        xTaskCreate(MotorTask, "neck_motor_task", 4096, this, 4, nullptr);

        auto& mcp_server = McpServer::GetInstance();

        mcp_server.AddTool("self.neck.turn",
            "Xoay co tuong doi tu vi tri hien tai: goc am la sang trai (vi du -90), goc duong la sang phai (vi du 90).",
            PropertyList({
                Property("angle", kPropertyTypeInteger, NECK_MIN_ANGLE, NECK_MAX_ANGLE)
            }),
            [this](const PropertyList& properties) -> ReturnValue {
                int delta = properties["angle"].value<int>();
                Turn(delta);
                int est_target = std::clamp(GetCurrentAngle() + delta, NECK_MIN_ANGLE, NECK_MAX_ANGLE);
                return std::string("{\"status\":\"ok\",\"delta\":") + std::to_string(delta) +
                       ",\"target_angle\":" + std::to_string(est_target) + "}";
            });

        mcp_server.AddTool("self.neck.look_at",
            "Quay co den mot goc tuyet doi (-170 den 170 do). 0 la nhin thang, -90 la quay sang trai, 90 la quay sang phai.",
            PropertyList({
                Property("angle", kPropertyTypeInteger, NECK_MIN_ANGLE, NECK_MAX_ANGLE)
            }),
            [this](const PropertyList& properties) -> ReturnValue {
                int target = std::clamp(properties["angle"].value<int>(), NECK_MIN_ANGLE, NECK_MAX_ANGLE);
                LookAt(target);
                return std::string("{\"status\":\"ok\",\"target_angle\":") + std::to_string(target) + "}";
            });

        mcp_server.AddTool("self.neck.center",
            "Quay co ve vi tri chinh giua nhin thang phia truoc (0 do).",
            PropertyList(),
            [this](const PropertyList&) -> ReturnValue {
                Center();
                return true;
            });

        mcp_server.AddTool("self.neck.shake_head",
            "Lac dau sang trai va phai 2 lan (dung khi tu choi, dua gion hoac nguoi dung yeu cau lac dau).",
            PropertyList(),
            [this](const PropertyList&) -> ReturnValue {
                ShakeHead();
                return true;
            });

        mcp_server.AddTool("self.neck.calibrate",
            "Can chinh thong so dong co co xoay va luu vao bo nho Flash NVS. Truyen 0 hoac bo qua neu khong muon doi thong so do.",
            PropertyList({
                Property("steps_per_rev", kPropertyTypeInteger, 0, 0, 51200),
                Property("shake_angle", kPropertyTypeInteger, 0, 0, 90),
                Property("speed_us", kPropertyTypeInteger, 0, 0, 4000)
            }),
            [this](const PropertyList& properties) -> ReturnValue {
                int new_steps = properties["steps_per_rev"].value<int>();
                int new_shake = properties["shake_angle"].value<int>();
                int new_speed = properties["speed_us"].value<int>();
                UpdateConfig(new_steps, new_speed, new_shake, -1);
                return BuildNeckJson();
            });

        mcp_server.AddTool("self.neck.get_status",
            "Xem thong so hien tai cua co xoay (goc hien tai, steps_per_rev, speed_us, shake_angle, invert_dir va lenh cuoi).",
            PropertyList(),
            [this](const PropertyList&) -> ReturnValue {
                return BuildNeckJson();
            });
    }

    std::string BuildNeckJson() const {
        std::lock_guard<std::mutex> lock(cfg_mutex_);
        char buf[256];
        snprintf(buf, sizeof(buf),
                 "{\"angle\":%d,\"steps_per_rev\":%d,\"shake_angle\":%d,\"speed_us\":%d,\"invert_dir\":%s}",
                 current_angle_, steps_per_rev_, shake_angle_, speed_us_, invert_dir_ ? "true" : "false");
        return std::string(buf);
    }

    void UpdateConfig(int new_steps, int new_speed, int new_shake, int new_invert) {
        std::lock_guard<std::mutex> lock(cfg_mutex_);
        if (new_steps >= 200 && new_steps <= 51200) steps_per_rev_ = new_steps;
        if (new_speed >= 80 && new_speed <= 4000) speed_us_ = new_speed;
        if (new_shake >= 10 && new_shake <= 90) shake_angle_ = new_shake;
        if (new_invert == 0 || new_invert == 1) invert_dir_ = (new_invert == 1);
        SaveConfigLocked();
    }

    int GetCurrentAngle() const {
        std::lock_guard<std::mutex> lock(cfg_mutex_);
        return current_angle_;
    }

    int GetStepsPerRev() const {
        std::lock_guard<std::mutex> lock(cfg_mutex_);
        return steps_per_rev_;
    }

    int GetSpeedUs() const {
        std::lock_guard<std::mutex> lock(cfg_mutex_);
        return speed_us_;
    }

    int GetShakeAngle() const {
        std::lock_guard<std::mutex> lock(cfg_mutex_);
        return shake_angle_;
    }

    bool GetInvertDir() const {
        std::lock_guard<std::mutex> lock(cfg_mutex_);
        return invert_dir_;
    }

    std::string GetLastCmd() const {
        std::lock_guard<std::mutex> lock(cfg_mutex_);
        return last_cmd_;
    }

    void LookAt(int angle) {
        if (!cmd_queue_) return;
        int target = std::clamp(angle, NECK_MIN_ANGLE, NECK_MAX_ANGLE);
        NeckCommand cmd = { CMD_MOVE_TO_ANGLE, target };
        xQueueSend(cmd_queue_, &cmd, 0);
    }

    void Turn(int delta) {
        if (!cmd_queue_) return;
        NeckCommand cmd = { CMD_TURN_RELATIVE, delta };
        xQueueSend(cmd_queue_, &cmd, 0);
    }

    void Center() {
        LookAt(0);
    }

    void SetZero() {
        if (!cmd_queue_) return;
        NeckCommand cmd = { CMD_SET_ZERO, 0 };
        xQueueSend(cmd_queue_, &cmd, 0);
    }

    void ShakeHead() {
        if (!cmd_queue_) return;
        NeckCommand cmd = { CMD_SHAKE_HEAD, 0 };
        xQueueSend(cmd_queue_, &cmd, 0);
    }
};

#endif // __NECK_CONTROLLER_H__
