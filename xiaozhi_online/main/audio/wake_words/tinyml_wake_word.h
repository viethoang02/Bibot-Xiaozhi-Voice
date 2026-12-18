#ifndef TINYML_WAKE_WORD_H
#define TINYML_WAKE_WORD_H

#include <atomic>
#include <condition_variable>
#include <deque>
#include <functional>
#include <mutex>
#include <string>
#include <vector>

#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

#include "audio_codec.h"
#include "wake_word.h"
#include "kws_engine.h"

class TinymlWakeWord : public WakeWord {
public:
    TinymlWakeWord();
    ~TinymlWakeWord();

    bool Initialize(AudioCodec* codec, srmodel_list_t* models_list) override;
    void Feed(const std::vector<int16_t>& data) override;
    void OnWakeWordDetected(std::function<void(const std::string& wake_word)> callback) override;
    void Start() override;
    void Stop() override;
    size_t GetFeedSize() override;
    void EncodeWakeWordData() override;
    bool GetWakeWordOpus(std::vector<uint8_t>& opus) override;
    const std::string& GetLastDetectedWakeWord() const override { return last_detected_wake_word_; }
    void SetSpeakingMode(bool speaking) override;
    bool SupportsSpeakingBargeIn() const override { return true; }
    int64_t GetLastDetectTimeUs() const override { return last_detect_us_.load(); }

private:
    static constexpr const char* kTargetClass = "hey_bibot";
    static constexpr const char* kWakeText = "Hey Bibot";
    static constexpr const char* kStopClass = "dung_lai";
    static constexpr const char* kStopText = "Dừng lại";
    static constexpr float kWakeConfThreshold = 0.80f;
    static constexpr float kBargeInWakeConfThreshold = 0.85f;
    static constexpr float kBargeInStopConfThreshold = 0.85f;
    static constexpr float kWakeMinMargin = 0.40f;
    static constexpr float kCmdMinMargin = 0.35f;
    static constexpr float kMaxNegProbSum = 0.20f;
    static constexpr int kNoiseGateRms = 180;
    static constexpr int kWakeNoiseGateRms = 240;
    static constexpr int kBargeInNoiseGateRms = 260;
    static constexpr int kActiveFrameRms = 100;
    static constexpr int kMinActiveFrames = 10;
    static constexpr int kWakeRequiredWins = 3;
    static constexpr int kCmdRequiredWins = 2;
    static constexpr int64_t kBargeInGraceMs = 350;
    static constexpr int kInferStrideFrames = 4;      // 4 x 20ms = 80ms stride (2-win confirm = 160ms)
    static constexpr size_t kMaxStoredChunks = 75;    // 75 x 20ms = 1.5s wake audio buffer
    static constexpr size_t kMaxPendingSamples = 16000;

    AudioCodec* codec_ = nullptr;
    kws_engine_t* engine_ = nullptr;
    std::function<void(const std::string& wake_word)> wake_word_detected_callback_;
    std::string last_detected_wake_word_ = kWakeText;

    std::atomic<bool> running_{false};
    std::atomic<bool> destroyed_{false};
    std::atomic<bool> speaking_mode_{false};
    std::atomic<int64_t> barge_in_arm_us_{0};
    std::atomic<int64_t> last_detect_us_{0};
    TaskHandle_t det_task_ = nullptr;

    std::mutex pcm_mutex_;
    std::deque<int16_t> pending_pcm_;

    std::mutex engine_mutex_;
    int32_t dc_acc_ = 0;
    bool dc_init_ = false;
    int frame_stride_cnt_ = 0;
    int prev_hit_class_ = -1;
    int prev_hit_cnt_ = 0;
    float prev_conf_sum_ = 0.0f;
    int noise_class_idx_ = 0;
    int unknown_class_idx_ = 1;
    int64_t last_cand_log_us_ = 0;

    std::mutex wake_word_pcm_mutex_;
    std::deque<std::vector<int16_t>> wake_word_pcm_;

    TaskHandle_t wake_word_encode_task_ = nullptr;
    StaticTask_t* wake_word_encode_task_buffer_ = nullptr;
    StackType_t* wake_word_encode_task_stack_ = nullptr;
    std::deque<std::vector<uint8_t>> wake_word_opus_;
    std::mutex wake_word_mutex_;
    std::condition_variable wake_word_cv_;

    void DetectionTask();
    void StoreWakeWordChunk(const int16_t* samples, size_t count);
};

#endif // TINYML_WAKE_WORD_H
