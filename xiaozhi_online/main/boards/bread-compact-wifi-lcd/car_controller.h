#ifndef __CAR_CONTROLLER_H__
#define __CAR_CONTROLLER_H__

#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <algorithm>
#include <atomic>
#include <string>
#include <vector>
#include <mutex>

#include <esp_log.h>
#include <esp_http_client.h>
#include <esp_http_server.h>
#include <esp_ota_ops.h>
#include <esp_system.h>
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <freertos/queue.h>
#include <freertos/timers.h>
#include <wifi_manager.h>

#include "application.h"
#include "board.h"
#include "display/display.h"
#include "mcp_server.h"
#include "settings.h"
#include "neck_controller.h"

// ============================================================================
// CAU HINH DIEU KHIEN XE ARDUINO UNO R4 QUA HTTP CUNG MANG WI-FI
// ============================================================================
#define CAR_DEFAULT_HOST       "10.0.37.100"
#define CAR_DEFAULT_SPR        1600
#define CAR_DEFAULT_ACC        3200
#define CAR_DEFAULT_DRIVE_RPM  90
#define CAR_DEFAULT_TURN_RPM   70
#define CAR_HARD_MAX_SPR       25600
#define CAR_HARD_MAX_RPM       300
#define CAR_HARD_MAX_TURN_RPM  240
#define CAR_HARD_MAX_ACC       20000
#define CAR_SPEED_PROFILE_VER  3
#define CAR_INVERT_MOTOR_1     false
#define CAR_INVERT_MOTOR_2     false
#define CAR_WEB_PORT           8080
#define CAR_WEB_CTRL_PORT      32769
#define CAR_HTTP_TIMEOUT_MS         5000
#define CAR_HTTP_RETRY_MS           200
#define CAR_DEFAULT_KEEPALIVE_MS    250
#define CAR_HARD_MAX_KEEPALIVE_MS   2000
// ============================================================================

class CarController {
private:
    static constexpr const char* TAG = "CarController";

    struct HttpCmd {
        char path[128];
        int auto_stop_ms;
    };

    NeckController* neck_ = nullptr;
    std::mutex mutex_;
    std::string host_ = CAR_DEFAULT_HOST;
    int spr_ = CAR_DEFAULT_SPR;
    int acc_ = CAR_DEFAULT_ACC;
    int drive_rpm_ = CAR_DEFAULT_DRIVE_RPM;
    int turn_rpm_ = CAR_DEFAULT_TURN_RPM;
    int keepalive_ms_ = CAR_DEFAULT_KEEPALIVE_MS;
    bool inv1_ = CAR_INVERT_MOTOR_1;
    bool inv2_ = CAR_INVERT_MOTOR_2;
    std::string last_result_ = "Chua gui lenh";
    std::string shown_ip_;
    int wifi_ready_ticks_ = 0;
    std::atomic<bool> driving_active_{false};
    std::string active_drive_path_;
    int64_t drive_end_us_ = 0;
    int64_t next_keepalive_us_ = 0;

    static const char* ResetReasonToString(esp_reset_reason_t r) {
        switch (r) {
            case ESP_RST_POWERON:  return "POWERON";
            case ESP_RST_SW:       return "SW_RESTART";
            case ESP_RST_PANIC:    return "PANIC_CRASH";
            case ESP_RST_INT_WDT:  return "INT_WDT";
            case ESP_RST_TASK_WDT: return "TASK_WDT";
            case ESP_RST_WDT:      return "OTHER_WDT";
            case ESP_RST_BROWNOUT: return "BROWNOUT_TUT_AP";
            case ESP_RST_DEEPSLEEP:return "DEEPSLEEP";
            default:               return "OTHER";
        }
    }

    QueueHandle_t http_queue_ = nullptr;
    httpd_handle_t httpd_ = nullptr;

    static std::string JsonEscape(const std::string& s) {
        std::string out;
        out.reserve(s.size() + 8);
        for (char c : s) {
            if (c == '"' || c == '\\') {
                out.push_back('\\');
                out.push_back(c);
            } else if (static_cast<unsigned char>(c) >= 0x20) {
                out.push_back(c);
            }
        }
        return out;
    }

    static std::string SanitizeHost(std::string s) {
        while (!s.empty() && (s.front() == ' ' || s.front() == '\t' || s.front() == '\r' || s.front() == '\n')) {
            s.erase(s.begin());
        }
        while (!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '\r' || s.back() == '\n' || s.back() == '/')) {
            s.pop_back();
        }
        if (s.rfind("http://", 0) == 0) s.erase(0, 7);
        else if (s.rfind("https://", 0) == 0) s.erase(0, 8);
        while (!s.empty() && s.back() == '/') s.pop_back();
        return s;
    }

    static std::string UrlDecode(const std::string& in) {
        std::string out;
        out.reserve(in.size());
        for (size_t i = 0; i < in.size(); ++i) {
            if (in[i] == '+') {
                out.push_back(' ');
            } else if (in[i] == '%' && i + 2 < in.size()) {
                char hex[3] = { in[i + 1], in[i + 2], '\0' };
                char* endp = nullptr;
                long v = strtol(hex, &endp, 16);
                if (endp == hex + 2) {
                    out.push_back(static_cast<char>(v));
                    i += 2;
                } else {
                    out.push_back(in[i]);
                }
            } else {
                out.push_back(in[i]);
            }
        }
        return out;
    }

    void LoadConfig() {
        Settings settings("car", false);
        std::string saved_host = SanitizeHost(settings.GetString("host", CAR_DEFAULT_HOST));
        if (!saved_host.empty()) host_ = saved_host;
        spr_ = std::clamp((int)settings.GetInt("spr", CAR_DEFAULT_SPR), 200, CAR_HARD_MAX_SPR);
        inv1_ = settings.GetInt("inv1", CAR_INVERT_MOTOR_1 ? 1 : 0) != 0;
        inv2_ = settings.GetInt("inv2", CAR_INVERT_MOTOR_2 ? 1 : 0) != 0;
        int saved_ka = (int)settings.GetInt("ka_ms", CAR_DEFAULT_KEEPALIVE_MS);
        keepalive_ms_ = (saved_ka <= 0) ? 0 : std::clamp(saved_ka, 120, CAR_HARD_MAX_KEEPALIVE_MS);
        int spd_ver = (int)settings.GetInt("spd_ver", 0);
        if (spd_ver < CAR_SPEED_PROFILE_VER) {
            acc_ = CAR_DEFAULT_ACC;
            drive_rpm_ = CAR_DEFAULT_DRIVE_RPM;
            turn_rpm_ = CAR_DEFAULT_TURN_RPM;
            Settings rw_settings("car", true);
            rw_settings.SetInt("spr", spr_);
            rw_settings.SetInt("acc", acc_);
            rw_settings.SetInt("drive_rpm", drive_rpm_);
            rw_settings.SetInt("turn_rpm", turn_rpm_);
            rw_settings.SetInt("inv1", inv1_ ? 1 : 0);
            rw_settings.SetInt("inv2", inv2_ ? 1 : 0);
            rw_settings.SetInt("ka_ms", keepalive_ms_);
            rw_settings.SetInt("spd_ver", CAR_SPEED_PROFILE_VER);
            ESP_LOGI(TAG, "Upgraded car speed profile v%d: host=%s, spr=%d, acc=%d, drive_rpm=%d, turn_rpm=%d, inv=%d/%d",
                     CAR_SPEED_PROFILE_VER, host_.c_str(), spr_, acc_, drive_rpm_, turn_rpm_, inv1_ ? 1 : 0, inv2_ ? 1 : 0);
        } else {
            acc_ = std::clamp((int)settings.GetInt("acc", CAR_DEFAULT_ACC), 100, CAR_HARD_MAX_ACC);
            drive_rpm_ = std::clamp((int)settings.GetInt("drive_rpm", CAR_DEFAULT_DRIVE_RPM), 10, CAR_HARD_MAX_RPM);
            turn_rpm_ = std::clamp((int)settings.GetInt("turn_rpm", CAR_DEFAULT_TURN_RPM), 10, CAR_HARD_MAX_TURN_RPM);
            ESP_LOGI(TAG, "Loaded car config: host=%s, spr=%d, acc=%d, drive_rpm=%d, turn_rpm=%d, inv=%d/%d",
                     host_.c_str(), spr_, acc_, drive_rpm_, turn_rpm_, inv1_ ? 1 : 0, inv2_ ? 1 : 0);
        }
    }

    void SaveConfig() {
        std::lock_guard<std::mutex> lock(mutex_);
        Settings settings("car", true);
        settings.SetString("host", host_);
        settings.SetInt("spr", spr_);
        settings.SetInt("acc", acc_);
        settings.SetInt("drive_rpm", drive_rpm_);
        settings.SetInt("turn_rpm", turn_rpm_);
        settings.SetInt("inv1", inv1_ ? 1 : 0);
        settings.SetInt("inv2", inv2_ ? 1 : 0);
        settings.SetInt("ka_ms", keepalive_ms_);
        settings.SetInt("spd_ver", CAR_SPEED_PROFILE_VER);
    }

    void SetLastResult(const std::string& res) {
        std::lock_guard<std::mutex> lock(mutex_);
        last_result_ = res;
    }

    void QueueHttpPath(const char* path, int auto_stop_ms = 0) {
        if (!http_queue_ || !path) return;
        HttpCmd cmd = {};
        strncpy(cmd.path, path, sizeof(cmd.path) - 1);
        cmd.path[sizeof(cmd.path) - 1] = '\0';
        cmd.auto_stop_ms = auto_stop_ms;
        xQueueSend(http_queue_, &cmd, 0);
    }

    void SendSetRpm(int left_rpm, int right_rpm, int auto_stop_ms = 0) {
        left_rpm = std::clamp(left_rpm, -CAR_HARD_MAX_RPM, CAR_HARD_MAX_RPM);
        right_rpm = std::clamp(right_rpm, -CAR_HARD_MAX_RPM, CAR_HARD_MAX_RPM);

        int spr, acc;
        bool inv1, inv2;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            spr = spr_;
            acc = acc_;
            inv1 = inv1_;
            inv2 = inv2_;
        }
        int r1 = inv1 ? -left_rpm : left_rpm;
        int r2 = inv2 ? -right_rpm : right_rpm;

        char buf[128];
        snprintf(buf, sizeof(buf), "/set?spr=%d&acc=%d&r1=%d&r2=%d", spr, acc, r1, r2);
        QueueHttpPath(buf, auto_stop_ms);
    }

    void SendStop(bool emergency = false) {
        driving_active_.store(false);
        {
            std::lock_guard<std::mutex> lock(mutex_);
            drive_end_us_ = 0;
            next_keepalive_us_ = 0;
            active_drive_path_.clear();
        }
        if (http_queue_ != nullptr) {
            xQueueReset(http_queue_); // Xoa ngay cac lenh chay cu con ton trong hang doi de DUNG uu tien so 1
        }
        QueueHttpPath(emergency ? "/estop" : "/stop");
    }

    void DriveForSeconds(int left_rpm, int right_rpm, int duration_ms) {
        driving_active_.store(false);
        {
            std::lock_guard<std::mutex> lock(mutex_);
            drive_end_us_ = 0;
            next_keepalive_us_ = 0;
            active_drive_path_.clear();
        }
        if (http_queue_ != nullptr) {
            xQueueReset(http_queue_); // Uu tien lenh di chuyen moi nhat, tranh don toa lenh cu khi mang tre
        }
        duration_ms = std::clamp(duration_ms, 300, 15000);
        SendSetRpm(left_rpm, right_rpm, duration_ms);
    }

    std::string BuildStatusJson() {
        auto& wifi = WifiManager::GetInstance();
        bool connected = wifi.IsConnected();
        std::string ssid = connected ? wifi.GetSsid() : "";
        std::string bibot_ip = connected ? wifi.GetIpAddress() : "0.0.0.0";

        std::string host, last_res;
        int spr, acc, drpm, trpm, ka_ms;
        bool inv1, inv2;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            host = host_;
            spr = spr_;
            acc = acc_;
            drpm = drive_rpm_;
            trpm = turn_rpm_;
            ka_ms = keepalive_ms_;
            inv1 = inv1_;
            inv2 = inv2_;
            last_res = last_result_;
        }

        const esp_partition_t* running = esp_ota_get_running_partition();
        const char* slot_name = running ? running->label : "unknown";
        const char* rst_name = ResetReasonToString(esp_reset_reason());

        int n_ang = neck_ ? neck_->GetCurrentAngle() : 0;
        int n_spr = neck_ ? neck_->GetStepsPerRev() : 1600;
        int n_spd = neck_ ? neck_->GetSpeedUs() : 800;
        int n_shk = neck_ ? neck_->GetShakeAngle() : 35;
        bool n_inv = neck_ ? neck_->GetInvertDir() : false;
        std::string n_last = neck_ ? JsonEscape(neck_->GetLastCmd()) : "N/A";

        std::vector<char> buf(1280, '\0');
        std::string esc_ssid = JsonEscape(ssid);
        std::string esc_host = JsonEscape(host);
        std::string esc_last = JsonEscape(last_res);
        const char* voice_mode = "online";
        snprintf(buf.data(), buf.size(),
                 "{\"slot\":\"%s\",\"reset_reason\":\"%s\",\"voice_mode\":\"%s\",\"wifi_connected\":%s,\"wifi_ssid\":\"%s\",\"bibot_ip\":\"%s\","
                 "\"web_ui\":\"http://%s:%d/\",\"arduino_ip\":\"%s\","
                 "\"spr\":%d,\"acc\":%d,\"drive_rpm\":%d,\"turn_rpm\":%d,\"ka_ms\":%d,\"inv1\":%d,\"inv2\":%d,\"last_result\":\"%s\","
                 "\"neck_angle\":%d,\"neck_spr\":%d,\"neck_speed_us\":%d,\"neck_shake_deg\":%d,"
                 "\"neck_invert\":%s,\"neck_last\":\"%s\"}",
                 slot_name,
                 rst_name,
                 voice_mode,
                 connected ? "true" : "false",
                 esc_ssid.c_str(),
                 bibot_ip.c_str(),
                 bibot_ip.c_str(),
                 CAR_WEB_PORT,
                 esc_host.c_str(),
                 spr,
                 acc,
                 drpm,
                 trpm,
                 ka_ms,
                 inv1 ? 1 : 0,
                 inv2 ? 1 : 0,
                 esc_last.c_str(),
                 n_ang,
                 n_spr,
                 n_spd,
                 n_shk,
                 n_inv ? "true" : "false",
                 n_last.c_str());
        return std::string(buf.data());
    }

    static esp_err_t WebRootHandler(httpd_req_t* req) {
        auto* self = static_cast<CarController*>(req->user_ctx);
        httpd_resp_set_type(req, "text/html; charset=utf-8");
        httpd_resp_set_hdr(req, "Connection", "close");

        static const char html_page[] =
            "<!DOCTYPE html><html><head><meta charset='utf-8'>"
            "<meta name='viewport' content='width=device-width,initial-scale=1'>"
            "<title>Bibot Car &amp; Neck Config</title>"
            "<style>"
            "body{font-family:system-ui,sans-serif;background:#111;color:#eee;max-width:560px;margin:0 auto;padding:14px}"
            ".card{background:#1b1f27;border:1px solid #2e3440;border-radius:10px;padding:14px;margin-bottom:12px}"
            "h3{margin:0 0 10px 0;color:#6cf} label{display:block;font-size:13px;color:#bbb;margin-top:8px}"
            "input{width:100%;box-sizing:border-box;padding:8px;margin-top:3px;border-radius:6px;border:1px solid #444;background:#0d1016;color:#fff;font-size:15px}"
            ".row{display:grid;grid-template-columns:1fr 1fr 1fr;gap:8px;margin-top:8px}"
            "button{padding:10px;border:0;border-radius:7px;background:#2e7d32;color:#fff;font-weight:600;cursor:pointer;font-size:14px}"
            ".b{background:#1565c0}.r{background:#c62828}.p{background:#6a1b9a}"
            ".info{font-family:monospace;font-size:13px;background:#0d1016;padding:8px;border-radius:6px;word-break:break-all}"
            "</style></head><body>"
            "<div class='card'><h3>Bibot Wi-Fi &amp; Arduino R4</h3>"
            "<div id='st' class='info'>Dang tai...</div></div>"
            "<div class='card'><b>Cau hinh Arduino R4 (luu NVS):</b>"
            "<label>IP Arduino UNO R4 (vd: 10.0.37.100)</label><input id='ip'>"
            "<div class='row'>"
            "<div><label>Steps/vong (spr)</label><input id='spr' type='number' min='200' max='25600'></div>"
            "<div><label>Gia toc (100..20000)</label><input id='acc' type='number' min='100' max='20000'></div>"
            "<div><label>Drive RPM (10..300)</label><input id='drpm' type='number' min='10' max='300'></div></div>"
            "<div class='row'>"
            "<div><label>Turn RPM (10..240)</label><input id='trpm' type='number' min='10' max='240'></div>"
            "<div><label>Dao banh 1 r1 (0/1)</label><input id='inv1' type='number' min='0' max='1'></div>"
            "<div><label>Dao banh 2 r2 (0/1)</label><input id='inv2' type='number' min='0' max='1'></div></div>"
            "<label>Keep-Alive ms (mac dinh 250; dat 0 neu R4 tu chay khong can nhac)</label><input id='ka' type='number' min='0' max='2000'>"
            "<br><button style='width:100%' onclick='saveCfg()'>Luu cau hinh</button>"
            "<div id='msg' style='margin-top:8px;font-size:13px;color:#4f8'></div></div>"
            "<div class='card'><b>Test Dong co Xe (UNO R4):</b>"
            "<div class='row'>"
            "<span></span><button class='b' onclick=\"t('forward')\">Tien len</button><span></span>"
            "<button class='b' onclick=\"t('left')\">Re trai</button><button class='r' onclick=\"t('stop')\">DUNG</button><button class='b' onclick=\"t('right')\">Re phai</button>"
            "<button class='p' onclick=\"t('ping')\">Ping R4</button><button class='b' onclick=\"t('backward')\">Lui lai</button><button class='r' onclick=\"t('estop')\">ESTOP</button>"
            "</div></div>"
            "<div class='card'><b>Co Xoay TMC2209 (EN=10, STEP=11, DIR=12):</b>"
            "<div id='nst' class='info' style='margin-top:6px'>Dang tai...</div>"
            "<div class='row'>"
            "<div><label>Steps/vong</label><input id='nspr' type='number'></div>"
            "<div><label>Speed (us)</label><input id='nspd' type='number'></div>"
            "<div><label>Dao DIR (0/1)</label><input id='ninv' type='number' min='0' max='1'></div></div>"
            "<button style='width:100%;margin-top:8px' onclick='saveNeck()'>Luu cau hinh co</button>"
            "<div class='row'>"
            "<button onclick=\"t('neck_left')\">Nhin -90</button><button onclick=\"t('neck_center')\">Ve giua 0</button><button onclick=\"t('neck_right')\">Nhin +90</button>"
            "<button class='b' onclick=\"t('neck_left90')\">Xoay -90</button><button class='r' onclick=\"t('neck_zero')\">Dat moc 0</button><button class='b' onclick=\"t('neck_right90')\">Xoay +90</button>"
            "</div><button class='p' style='width:100%;margin-top:8px' onclick=\"t('neck_shake')\">Lac dau</button></div>"
            "<div class='card'><b>Nap Firmware qua Wi-Fi (xiaozhi.bin):</b>"
            "<input type='file' id='bin' accept='.bin' style='margin-top:8px'>"
            "<button id='obtn' class='b' style='width:100%;margin-top:8px' onclick='upOta()'>Upload &amp; Flash OTA</button>"
            "<progress id='pg' value='0' max='100' style='width:100%;height:16px;margin-top:8px'></progress>"
            "<div id='omsg' style='margin-top:6px;font-size:13px;color:#4f8'></div></div>"
            "<script>"
            "let loaded=false,busy=false;"
            "function syncInputs(s){document.getElementById('ip').value=s.arduino_ip;document.getElementById('spr').value=s.spr;document.getElementById('acc').value=s.acc;document.getElementById('drpm').value=s.drive_rpm;document.getElementById('trpm').value=s.turn_rpm;document.getElementById('ka').value=s.ka_ms;document.getElementById('inv1').value=s.inv1;document.getElementById('inv2').value=s.inv2;"
            "document.getElementById('nspr').value=s.neck_spr;document.getElementById('nspd').value=s.neck_speed_us;document.getElementById('ninv').value=s.neck_invert?1:0;}"
            "async function load(){if(busy)return;try{const s=await fetch('/status').then(r=>r.json());"
            "document.getElementById('st').textContent=`Mode: ${s.voice_mode} | Slot: ${s.slot} (${s.reset_reason}) | WiFi: ${s.wifi_ssid} | Bibot: ${s.bibot_ip} | R4: ${s.arduino_ip} | spr=${s.spr}, acc=${s.acc}, rpm=${s.drive_rpm}/${s.turn_rpm}, ka=${s.ka_ms}ms, inv=${s.inv1}/${s.inv2} | Last: ${s.last_result}`;"
            "document.getElementById('nst').textContent=`Goc: ${s.neck_angle} do | Steps/vong: ${s.neck_spr} | Speed: ${s.neck_speed_us}us | Inv: ${s.neck_invert?1:0} | Last: ${s.neck_last}`;"
            "if(!loaded){syncInputs(s);loaded=true;}}catch(e){}}"
            "async function saveCfg(){const q=`ip=${encodeURIComponent(document.getElementById('ip').value)}&spr=${document.getElementById('spr').value}&acc=${document.getElementById('acc').value}&drive_rpm=${document.getElementById('drpm').value}&turn_rpm=${document.getElementById('trpm').value}&ka_ms=${document.getElementById('ka').value}&inv1=${document.getElementById('inv1').value}&inv2=${document.getElementById('inv2').value}`;"
            "const r=await fetch('/config?'+q,{method:'POST'}).then(x=>x.json());syncInputs(r);document.getElementById('msg').textContent=`Da luu! IP=${r.arduino_ip} | spr=${r.spr}, acc=${r.acc}, drive=${r.drive_rpm}, turn=${r.turn_rpm}, ka=${r.ka_ms}ms, inv=${r.inv1}/${r.inv2}`;load();}"
            "async function saveNeck(){const q=`neck_spr=${document.getElementById('nspr').value}&neck_speed_us=${document.getElementById('nspd').value}&neck_invert=${document.getElementById('ninv').value}`;"
            "const r=await fetch('/config?'+q,{method:'POST'}).then(x=>x.json());syncInputs(r);load();}"
            "async function t(c){await fetch('/test?cmd='+c,{method:'POST'});setTimeout(load,300);}"
            "function upOta(){const f=document.getElementById('bin').files[0];if(!f){alert('Chon file xiaozhi.bin truoc!');return;}"
            "busy=true;document.getElementById('obtn').disabled=true;document.getElementById('omsg').textContent='Dang nap OTA...';"
            "const x=new XMLHttpRequest();x.open('POST','/ota',true);"
            "x.upload.onprogress=e=>{if(e.lengthComputable)document.getElementById('pg').value=(e.loaded*100)/e.total;};"
            "x.onload=()=>{document.getElementById('omsg').textContent=x.status===200?x.responseText:'Loi: '+x.responseText;if(x.status!==200){busy=false;document.getElementById('obtn').disabled=false;}};"
            "x.onerror=()=>{document.getElementById('omsg').textContent='Mat ket noi hoac dang khoi dong lai!';busy=false;document.getElementById('obtn').disabled=false;};"
            "x.send(f);}"
            "setInterval(load,2000);load();"
            "</script></body></html>";

        (void)self;
        httpd_resp_sendstr(req, html_page);
        return ESP_OK;
    }

    static esp_err_t WebStatusHandler(httpd_req_t* req) {
        auto* self = static_cast<CarController*>(req->user_ctx);
        httpd_resp_set_type(req, "application/json");
        httpd_resp_set_hdr(req, "Connection", "close");
        std::string json = self->BuildStatusJson();
        httpd_resp_sendstr(req, json.c_str());
        return ESP_OK;
    }

    static esp_err_t WebConfigHandler(httpd_req_t* req) {
        auto* self = static_cast<CarController*>(req->user_ctx);
        httpd_resp_set_hdr(req, "Connection", "close");
        char query[256] = {0};
        if (httpd_req_get_url_query_str(req, query, sizeof(query)) == ESP_OK) {
            char val[96];
            if (httpd_query_key_value(query, "ip", val, sizeof(val)) == ESP_OK) {
                std::string ip = SanitizeHost(UrlDecode(val));
                if (!ip.empty()) {
                    std::lock_guard<std::mutex> lock(self->mutex_);
                    self->host_ = ip;
                }
            }
            if (httpd_query_key_value(query, "spr", val, sizeof(val)) == ESP_OK) {
                int v = atoi(val);
                if (v > 0) {
                    std::lock_guard<std::mutex> lock(self->mutex_);
                    self->spr_ = std::clamp(v, 200, CAR_HARD_MAX_SPR);
                }
            }
            if (httpd_query_key_value(query, "acc", val, sizeof(val)) == ESP_OK) {
                int v = atoi(val);
                if (v > 0) {
                    std::lock_guard<std::mutex> lock(self->mutex_);
                    self->acc_ = std::clamp(v, 100, CAR_HARD_MAX_ACC);
                }
            }
            if (httpd_query_key_value(query, "drive_rpm", val, sizeof(val)) == ESP_OK) {
                int v = atoi(val);
                if (v > 0) {
                    std::lock_guard<std::mutex> lock(self->mutex_);
                    self->drive_rpm_ = std::clamp(v, 10, CAR_HARD_MAX_RPM);
                }
            }
            if (httpd_query_key_value(query, "turn_rpm", val, sizeof(val)) == ESP_OK) {
                int v = atoi(val);
                if (v > 0) {
                    std::lock_guard<std::mutex> lock(self->mutex_);
                    self->turn_rpm_ = std::clamp(v, 10, CAR_HARD_MAX_TURN_RPM);
                }
            }
            if (httpd_query_key_value(query, "inv1", val, sizeof(val)) == ESP_OK) {
                std::lock_guard<std::mutex> lock(self->mutex_);
                self->inv1_ = (atoi(val) != 0);
            }
            if (httpd_query_key_value(query, "inv2", val, sizeof(val)) == ESP_OK) {
                std::lock_guard<std::mutex> lock(self->mutex_);
                self->inv2_ = (atoi(val) != 0);
            }
            if (httpd_query_key_value(query, "ka_ms", val, sizeof(val)) == ESP_OK) {
                int v = atoi(val);
                std::lock_guard<std::mutex> lock(self->mutex_);
                self->keepalive_ms_ = (v <= 0) ? 0 : std::clamp(v, 120, CAR_HARD_MAX_KEEPALIVE_MS);
            }
            self->SaveConfig();

            if (self->neck_) {
                int n_spr = 0, n_spd = 0, n_shk = 0, n_inv = -1;
                bool neck_changed = false;
                if (httpd_query_key_value(query, "neck_spr", val, sizeof(val)) == ESP_OK) {
                    n_spr = atoi(val);
                    neck_changed = true;
                }
                if (httpd_query_key_value(query, "neck_speed_us", val, sizeof(val)) == ESP_OK) {
                    n_spd = atoi(val);
                    neck_changed = true;
                }
                if (httpd_query_key_value(query, "neck_shake", val, sizeof(val)) == ESP_OK) {
                    n_shk = atoi(val);
                    neck_changed = true;
                }
                if (httpd_query_key_value(query, "neck_invert", val, sizeof(val)) == ESP_OK) {
                    n_inv = atoi(val) ? 1 : 0;
                    neck_changed = true;
                }
                if (neck_changed) {
                    self->neck_->UpdateConfig(n_spr, n_spd, n_shk, n_inv);
                }
            }
        }
        httpd_resp_set_type(req, "application/json");
        std::string json = self->BuildStatusJson();
        httpd_resp_sendstr(req, json.c_str());
        return ESP_OK;
    }

    static esp_err_t WebTestHandler(httpd_req_t* req) {
        auto* self = static_cast<CarController*>(req->user_ctx);
        char query[64] = {0};
        char cmd[32] = {0};
        if (httpd_req_get_url_query_str(req, query, sizeof(query)) == ESP_OK) {
            httpd_query_key_value(query, "cmd", cmd, sizeof(cmd));
        }

        int drpm, trpm;
        {
            std::lock_guard<std::mutex> lock(self->mutex_);
            drpm = self->drive_rpm_;
            trpm = self->turn_rpm_;
        }

        if (strcmp(cmd, "forward") == 0) self->DriveForSeconds(drpm, drpm, 2000);
        else if (strcmp(cmd, "backward") == 0) self->DriveForSeconds(-drpm, -drpm, 2000);
        else if (strcmp(cmd, "left") == 0) self->DriveForSeconds(trpm, -trpm, 1200);
        else if (strcmp(cmd, "right") == 0) self->DriveForSeconds(-trpm, trpm, 1200);
        else if (strcmp(cmd, "stop") == 0) self->SendStop(false);
        else if (strcmp(cmd, "estop") == 0) self->SendStop(true);
        else if (strcmp(cmd, "ping") == 0) self->QueueHttpPath("/");
        else if (strcmp(cmd, "neck_left") == 0 && self->neck_) self->neck_->LookAt(-90);
        else if (strcmp(cmd, "neck_right") == 0 && self->neck_) self->neck_->LookAt(90);
        else if (strcmp(cmd, "neck_left90") == 0 && self->neck_) self->neck_->Turn(-90);
        else if (strcmp(cmd, "neck_right90") == 0 && self->neck_) self->neck_->Turn(90);
        else if (strcmp(cmd, "neck_center") == 0 && self->neck_) self->neck_->Center();
        else if (strcmp(cmd, "neck_zero") == 0 && self->neck_) self->neck_->SetZero();
        else if (strcmp(cmd, "neck_shake") == 0 && self->neck_) self->neck_->ShakeHead();

        httpd_resp_set_type(req, "application/json");
        httpd_resp_set_hdr(req, "Connection", "close");
        httpd_resp_sendstr(req, "{\"ok\":true}");
        return ESP_OK;
    }

    static esp_err_t WebOtaHandler(httpd_req_t* req) {
        auto* self = static_cast<CarController*>(req->user_ctx);
        httpd_resp_set_hdr(req, "Connection", "close");

        const esp_partition_t* update_partition = esp_ota_get_next_update_partition(nullptr);
        if (!update_partition) {
            httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "No OTA partition");
            return ESP_FAIL;
        }
        if (req->content_len <= 0 || static_cast<size_t>(req->content_len) > update_partition->size) {
            httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Invalid firmware size");
            return ESP_FAIL;
        }

        char* buf = static_cast<char*>(malloc(4096));
        if (!buf) {
            httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "OOM");
            return ESP_FAIL;
        }

        self->SendStop(false);
        Board::GetInstance().SetPowerSaveLevel(PowerSaveLevel::PERFORMANCE);
        auto& app = Application::GetInstance();
        auto& audio = app.GetAudioService();
        bool was_wake = audio.IsWakeWordRunning();
        bool was_proc = audio.IsAudioProcessorRunning();
        if (was_wake) audio.EnableWakeWordDetection(false);
        if (was_proc) audio.EnableVoiceProcessing(false);
        vTaskDelay(pdMS_TO_TICKS(150));

        ESP_LOGI(TAG, "[OTA] Bat dau nap %d bytes vao %s...", req->content_len, update_partition->label);
        esp_ota_handle_t ota_handle = 0;
        esp_err_t err = esp_ota_begin(update_partition, OTA_WITH_SEQUENTIAL_WRITES, &ota_handle);
        if (err != ESP_OK) {
            free(buf);
            if (was_wake && app.GetDeviceState() == kDeviceStateIdle) audio.EnableWakeWordDetection(true);
            ESP_LOGE(TAG, "[OTA] esp_ota_begin loi: %s", esp_err_to_name(err));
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
                if (was_wake && app.GetDeviceState() == kDeviceStateIdle) audio.EnableWakeWordDetection(true);
                ESP_LOGE(TAG, "[OTA] Loi nhan du lieu mang (%d)", ret);
                httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "Receive error");
                return ESP_FAIL;
            }
            err = esp_ota_write(ota_handle, buf, static_cast<size_t>(ret));
            if (err != ESP_OK) {
                esp_ota_abort(ota_handle);
                free(buf);
                if (was_wake && app.GetDeviceState() == kDeviceStateIdle) audio.EnableWakeWordDetection(true);
                ESP_LOGE(TAG, "[OTA] esp_ota_write loi: %s", esp_err_to_name(err));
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
            if (was_wake && app.GetDeviceState() == kDeviceStateIdle) audio.EnableWakeWordDetection(true);
            ESP_LOGE(TAG, "[OTA] esp_ota_end loi: %s", esp_err_to_name(err));
            httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, esp_err_to_name(err));
            return ESP_FAIL;
        }

        err = esp_ota_set_boot_partition(update_partition);
        if (err != ESP_OK) {
            if (was_wake && app.GetDeviceState() == kDeviceStateIdle) audio.EnableWakeWordDetection(true);
            ESP_LOGE(TAG, "[OTA] set_boot_partition loi: %s", esp_err_to_name(err));
            httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, esp_err_to_name(err));
            return ESP_FAIL;
        }

        ESP_LOGI(TAG, "[OTA] Thanh cong (%d bytes)! Khoi dong lai vao %s...", received, update_partition->label);
        httpd_resp_set_type(req, "text/plain; charset=utf-8");
        httpd_resp_sendstr(req, "OTA OK! Dang khoi dong lai ESP32-S3...\n");
        vTaskDelay(pdMS_TO_TICKS(600));
        esp_restart();
        return ESP_OK;
    }

    void ManageWebServerLifecycle() {
        auto& wifi = WifiManager::GetInstance();
        if (!wifi.IsConnected() || wifi.IsConfigMode()) {
            wifi_ready_ticks_ = 0;
            if (httpd_ != nullptr) {
                httpd_stop(httpd_);
                httpd_ = nullptr;
                ESP_LOGI(TAG, "Stopped Car Web UI on port %d (WiFi disconnected/config mode)", CAR_WEB_PORT);
            }
            shown_ip_.clear();
            return;
        }

        std::string ip = wifi.GetIpAddress();
        if (ip.empty() || ip == "0.0.0.0") {
            wifi_ready_ticks_ = 0;
            return;
        }

        // Doi 3 giay sau khi co IP de ActivationTask chay xong Assets::Apply() (tranh xung dot font LVGL & dinh dong TLS)
        if (wifi_ready_ticks_ < 3) {
            wifi_ready_ticks_++;
            return;
        }

        if (httpd_ == nullptr) {
            httpd_config_t cfg = HTTPD_DEFAULT_CONFIG();
            cfg.server_port = CAR_WEB_PORT;
            cfg.ctrl_port = CAR_WEB_CTRL_PORT;
            cfg.stack_size = 8192;
            cfg.max_open_sockets = 2;
            cfg.max_uri_handlers = 8;
            cfg.recv_wait_timeout = 30;
            cfg.send_wait_timeout = 30;
            cfg.lru_purge_enable = true;
            if (httpd_start(&httpd_, &cfg) == ESP_OK) {
                httpd_uri_t u_root   = { .uri = "/",       .method = HTTP_GET,  .handler = WebRootHandler,   .user_ctx = this };
                httpd_uri_t u_status = { .uri = "/status", .method = HTTP_GET,  .handler = WebStatusHandler, .user_ctx = this };
                httpd_uri_t u_cfg    = { .uri = "/config", .method = HTTP_POST, .handler = WebConfigHandler, .user_ctx = this };
                httpd_uri_t u_test   = { .uri = "/test",   .method = HTTP_POST, .handler = WebTestHandler,   .user_ctx = this };
                httpd_uri_t u_ota    = { .uri = "/ota",    .method = HTTP_POST, .handler = WebOtaHandler,    .user_ctx = this };
                httpd_register_uri_handler(httpd_, &u_root);
                httpd_register_uri_handler(httpd_, &u_status);
                httpd_register_uri_handler(httpd_, &u_cfg);
                httpd_register_uri_handler(httpd_, &u_test);
                httpd_register_uri_handler(httpd_, &u_ota);

                std::string host;
                {
                    std::lock_guard<std::mutex> lock(mutex_);
                    host = host_;
                }
                ESP_LOGI(TAG, "Car Web Config & Test UI: http://%s:%d/ (Arduino R4 IP: %s)",
                         ip.c_str(), CAR_WEB_PORT, host.c_str());
            }
        }

        if (httpd_ != nullptr && shown_ip_ != ip) {
            shown_ip_ = ip;
            std::string notif = std::string("Web xe: ") + ip + ":" + std::to_string(CAR_WEB_PORT);
            Application::GetInstance().Schedule([notif]() {
                auto* display = Board::GetInstance().GetDisplay();
                if (display != nullptr && display->IsSetupUICalled()) {
                    display->ShowNotification(notif, 8000);
                }
            });
        }
    }

    bool SendHttpPath(const std::string& host, const char* path, int max_attempts, int timeout_ms, bool quiet = false) {
        if (!path || host.empty()) {
            return false;
        }
        char url[224];
        snprintf(url, sizeof(url), "http://%s%s", host.c_str(), path);

        for (int attempt = 1; attempt <= max_attempts; ++attempt) {
            if (!quiet || attempt > 1) {
                ESP_LOGI(TAG, "HTTP GET -> %s (try %d/%d, timeout=%dms)",
                         url, attempt, max_attempts, timeout_ms);
            }

            esp_http_client_config_t cfg = {};
            cfg.url = url;
            cfg.timeout_ms = timeout_ms;
            cfg.method = HTTP_METHOD_GET;
            cfg.disable_auto_redirect = true;

            esp_http_client_handle_t client = esp_http_client_init(&cfg);
            if (!client) {
                SetLastResult("Loi khoi tao HTTP");
                return false;
            }
            esp_http_client_set_header(client, "Connection", "close");

            esp_err_t err = esp_http_client_perform(client);
            esp_http_client_cleanup(client);

            if (err == ESP_OK || err == ESP_ERR_HTTP_CONNECTION_CLOSED || err == ESP_ERR_HTTP_EAGAIN) {
                if (!quiet) {
                    ESP_LOGI(TAG, "UNO R4 OK (%s)", path);
                }
                SetLastResult(std::string("OK: ") + path);
                return true;
            }

            ESP_LOGW(TAG, "HTTP loi toi %s (try %d/%d): %s",
                     host.c_str(), attempt, max_attempts, esp_err_to_name(err));
            SetLastResult(std::string("Loi: ") + esp_err_to_name(err));
            if (attempt < max_attempts) {
                // Neu co lenh moi (dac biet la /stop) vua vao hang doi thi ngat retry cu ngay lap tuc
                if (http_queue_ != nullptr && uxQueueMessagesWaiting(http_queue_) > 0 &&
                    strcmp(path, "/stop") != 0 && strcmp(path, "/estop") != 0) {
                    return false;
                }
                vTaskDelay(pdMS_TO_TICKS(CAR_HTTP_RETRY_MS));
            }
        }
        return false;
    }

    static void HttpWorkerTask(void* arg) {
        auto* self = static_cast<CarController*>(arg);
        HttpCmd cmd;
        while (true) {
            self->ManageWebServerLifecycle();

            TickType_t wait_ticks = self->driving_active_.load() ? pdMS_TO_TICKS(25) : pdMS_TO_TICKS(1000);
            if (xQueueReceive(self->http_queue_, &cmd, wait_ticks) != pdTRUE) {
                if (!self->driving_active_.load() || !WifiManager::GetInstance().IsConnected()) {
                    continue;
                }

                std::string host;
                std::string ka_path;
                int64_t end_us = 0;
                int64_t next_ka_us = 0;
                int ka_ms = CAR_DEFAULT_KEEPALIVE_MS;
                {
                    std::lock_guard<std::mutex> lock(self->mutex_);
                    host = self->host_;
                    ka_path = self->active_drive_path_;
                    end_us = self->drive_end_us_;
                    next_ka_us = self->next_keepalive_us_;
                    ka_ms = self->keepalive_ms_;
                }

                int64_t now_us = esp_timer_get_time();
                if (now_us >= end_us) {
                    self->driving_active_.store(false);
                    self->SendHttpPath(host, "/stop", 3, CAR_HTTP_TIMEOUT_MS);
                } else if (ka_ms > 0 && !ka_path.empty() && now_us >= next_ka_us) {
                    self->SendHttpPath(host, ka_path.c_str(), 1, 1000, true);
                    int64_t finish_us = esp_timer_get_time();
                    int64_t next_t = now_us + static_cast<int64_t>(ka_ms) * 1000LL;
                    if (next_t < finish_us + 50000LL) {
                        next_t = finish_us + 50000LL;
                    }
                    std::lock_guard<std::mutex> lock(self->mutex_);
                    self->next_keepalive_us_ = next_t;
                }
                continue;
            }

            if (!WifiManager::GetInstance().IsConnected()) {
                ESP_LOGW(TAG, "WiFi chua ket noi! Bo qua lenh: %s", cmd.path);
                self->SetLastResult("WiFi chua ket noi");
                self->driving_active_.store(false);
                continue;
            }

            std::string host;
            {
                std::lock_guard<std::mutex> lock(self->mutex_);
                host = self->host_;
            }
            if (host.empty()) {
                self->SetLastResult("Chua co IP Arduino R4");
                self->driving_active_.store(false);
                continue;
            }

            bool is_stop_cmd = (strcmp(cmd.path, "/stop") == 0) || (strcmp(cmd.path, "/estop") == 0);
            if (is_stop_cmd) {
                self->driving_active_.store(false);
            }

            int max_attempts = is_stop_cmd ? 3 : 2;
            bool ok = self->SendHttpPath(host, cmd.path, max_attempts, CAR_HTTP_TIMEOUT_MS);
            if (ok && !is_stop_cmd && cmd.auto_stop_ms > 0) {
                int64_t now_us = esp_timer_get_time();
                {
                    std::lock_guard<std::mutex> lock(self->mutex_);
                    self->active_drive_path_ = cmd.path;
                    self->drive_end_us_ = now_us + static_cast<int64_t>(cmd.auto_stop_ms) * 1000LL;
                    self->next_keepalive_us_ = (self->keepalive_ms_ > 0)
                        ? (now_us + static_cast<int64_t>(self->keepalive_ms_) * 1000LL)
                        : INT64_MAX;
                }
                self->driving_active_.store(true);
            }
        }
    }

public:
    explicit CarController(NeckController* neck = nullptr) : neck_(neck) {
        LoadConfig();

        http_queue_ = xQueueCreate(8, sizeof(HttpCmd));
        xTaskCreate(HttpWorkerTask, "car_http_worker", 8192, this, 5, nullptr);

        auto& mcp = McpServer::GetInstance();

        mcp.AddTool("self.car.move_forward",
            "Dieu khien xe robot di thang tien len phia truoc. Tham so: rpm (toc do 10..300; truyen 0 hoac bo qua de dung toc do mac dinh da luu), seconds (thoi gian chay 1..15 giay, mac dinh 3).",
            PropertyList({
                Property("rpm", kPropertyTypeInteger, 0, 0, CAR_HARD_MAX_RPM),
                Property("seconds", kPropertyTypeInteger, 3, 1, 15)
            }),
            [this](const PropertyList& props) -> ReturnValue {
                int rpm = props["rpm"].value<int>();
                if (rpm <= 0) {
                    std::lock_guard<std::mutex> lock(mutex_);
                    rpm = drive_rpm_;
                }
                rpm = std::clamp(rpm, 10, CAR_HARD_MAX_RPM);
                int sec = props["seconds"].value<int>();
                DriveForSeconds(rpm, rpm, sec * 1000);
                return std::string("{\"action\":\"forward\",\"rpm\":") + std::to_string(rpm) +
                       ",\"seconds\":" + std::to_string(sec) + "}";
            });

        mcp.AddTool("self.car.move_backward",
            "Dieu khien xe robot chay lui ve phia sau. Tham so: rpm (toc do 10..300; truyen 0 hoac bo qua de dung toc do mac dinh da luu), seconds (thoi gian chay 1..15 giay, mac dinh 3).",
            PropertyList({
                Property("rpm", kPropertyTypeInteger, 0, 0, CAR_HARD_MAX_RPM),
                Property("seconds", kPropertyTypeInteger, 3, 1, 15)
            }),
            [this](const PropertyList& props) -> ReturnValue {
                int rpm = props["rpm"].value<int>();
                if (rpm <= 0) {
                    std::lock_guard<std::mutex> lock(mutex_);
                    rpm = drive_rpm_;
                }
                rpm = std::clamp(rpm, 10, CAR_HARD_MAX_RPM);
                int sec = props["seconds"].value<int>();
                DriveForSeconds(-rpm, -rpm, sec * 1000);
                return std::string("{\"action\":\"backward\",\"rpm\":") + std::to_string(rpm) +
                       ",\"seconds\":" + std::to_string(sec) + "}";
            });

        mcp.AddTool("self.car.turn_left",
            "Dieu khien xe robot re trai / xoay trai tai cho. Tham so: rpm (toc do 10..240; truyen 0 hoac bo qua de dung toc do re mac dinh da luu), seconds (thoi gian xoay 1..10 giay, mac dinh 2).",
            PropertyList({
                Property("rpm", kPropertyTypeInteger, 0, 0, CAR_HARD_MAX_TURN_RPM),
                Property("seconds", kPropertyTypeInteger, 2, 1, 10)
            }),
            [this](const PropertyList& props) -> ReturnValue {
                int rpm = props["rpm"].value<int>();
                if (rpm <= 0) {
                    std::lock_guard<std::mutex> lock(mutex_);
                    rpm = turn_rpm_;
                }
                rpm = std::clamp(rpm, 10, CAR_HARD_MAX_TURN_RPM);
                int sec = props["seconds"].value<int>();
                DriveForSeconds(rpm, -rpm, sec * 1000);
                return std::string("{\"action\":\"turn_left\",\"rpm\":") + std::to_string(rpm) +
                       ",\"seconds\":" + std::to_string(sec) + "}";
            });

        mcp.AddTool("self.car.turn_right",
            "Dieu khien xe robot re phai / xoay phai tai cho. Tham so: rpm (toc do 10..240; truyen 0 hoac bo qua de dung toc do re mac dinh da luu), seconds (thoi gian xoay 1..10 giay, mac dinh 2).",
            PropertyList({
                Property("rpm", kPropertyTypeInteger, 0, 0, CAR_HARD_MAX_TURN_RPM),
                Property("seconds", kPropertyTypeInteger, 2, 1, 10)
            }),
            [this](const PropertyList& props) -> ReturnValue {
                int rpm = props["rpm"].value<int>();
                if (rpm <= 0) {
                    std::lock_guard<std::mutex> lock(mutex_);
                    rpm = turn_rpm_;
                }
                rpm = std::clamp(rpm, 10, CAR_HARD_MAX_TURN_RPM);
                int sec = props["seconds"].value<int>();
                DriveForSeconds(-rpm, rpm, sec * 1000);
                return std::string("{\"action\":\"turn_right\",\"rpm\":") + std::to_string(rpm) +
                       ",\"seconds\":" + std::to_string(sec) + "}";
            });

        mcp.AddTool("self.car.stop",
            "Dung xe robot ngay lap tuc. Dat emergency=true neu nguoi dung yeu cau dung khan cap.",
            PropertyList({
                Property("emergency", kPropertyTypeBoolean, false)
            }),
            [this](const PropertyList& props) -> ReturnValue {
                bool emergency = props["emergency"].value<bool>();
                SendStop(emergency);
                return true;
            });

        mcp.AddTool("self.car.set_ip",
            "Cai dat dia chi IP cua mach Arduino UNO R4 WiFi trong cung mang LAN (luu vao Flash NVS). Vi du: 192.168.1.50.",
            PropertyList({
                Property("ip", kPropertyTypeString)
            }),
            [this](const PropertyList& props) -> ReturnValue {
                std::string ip = SanitizeHost(props["ip"].value<std::string>());
                if (ip.empty()) {
                    return std::string("{\"error\":\"invalid_ip\"}");
                }
                {
                    std::lock_guard<std::mutex> lock(mutex_);
                    host_ = ip;
                }
                SaveConfig();
                return std::string("{\"status\":\"ok\",\"arduino_ip\":\"") + ip + "\"}";
            });

        mcp.AddTool("self.car.calibrate",
            "Can chinh buoc/vong (spr), gia toc (acc) va toc do mac dinh cua xe va luu vao NVS. Truyen 0 neu khong doi thong so do.",
            PropertyList({
                Property("spr", kPropertyTypeInteger, 0, 0, CAR_HARD_MAX_SPR),
                Property("acc", kPropertyTypeInteger, 0, 0, CAR_HARD_MAX_ACC),
                Property("drive_rpm", kPropertyTypeInteger, 0, 0, CAR_HARD_MAX_RPM),
                Property("turn_rpm", kPropertyTypeInteger, 0, 0, CAR_HARD_MAX_TURN_RPM)
            }),
            [this](const PropertyList& props) -> ReturnValue {
                int new_spr = props["spr"].value<int>();
                int new_acc = props["acc"].value<int>();
                int new_drpm = props["drive_rpm"].value<int>();
                int new_trpm = props["turn_rpm"].value<int>();
                {
                    std::lock_guard<std::mutex> lock(mutex_);
                    if (new_spr >= 200) spr_ = std::clamp(new_spr, 200, CAR_HARD_MAX_SPR);
                    if (new_acc >= 100) acc_ = std::clamp(new_acc, 100, CAR_HARD_MAX_ACC);
                    if (new_drpm >= 10) drive_rpm_ = std::clamp(new_drpm, 10, CAR_HARD_MAX_RPM);
                    if (new_trpm >= 10) turn_rpm_ = std::clamp(new_trpm, 10, CAR_HARD_MAX_TURN_RPM);
                }
                SaveConfig();
                return BuildStatusJson();
            });

        mcp.AddTool("self.car.get_status",
            "Xem IP hien tai cua Bibot, dia chi trang web cau hinh (cong 8080), IP Arduino R4 va trang thai ket noi.",
            PropertyList(),
            [this](const PropertyList&) -> ReturnValue {
                return BuildStatusJson();
            });
    }
};

#endif // __CAR_CONTROLLER_H__
