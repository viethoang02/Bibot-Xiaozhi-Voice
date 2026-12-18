#include "tinyml_wake_word.h"
#include "audio_service.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <esp_heap_caps.h>
#include <esp_log.h>
#include <esp_timer.h>

#define TAG "TinymlWakeWord"

TinymlWakeWord::TinymlWakeWord() = default;

TinymlWakeWord::~TinymlWakeWord() {
    running_ = false;
    destroyed_ = true;
    if (det_task_ != nullptr) {
        xTaskNotifyGive(det_task_);
        vTaskDelay(pdMS_TO_TICKS(50));
        det_task_ = nullptr;
    }
    {
        std::lock_guard<std::mutex> eng_lock(engine_mutex_);
        if (engine_ != nullptr) {
            heap_caps_free(engine_);
            engine_ = nullptr;
        }
    }
    if (wake_word_encode_task_stack_ != nullptr) {
        heap_caps_free(wake_word_encode_task_stack_);
        wake_word_encode_task_stack_ = nullptr;
    }
    if (wake_word_encode_task_buffer_ != nullptr) {
        heap_caps_free(wake_word_encode_task_buffer_);
        wake_word_encode_task_buffer_ = nullptr;
    }
}

bool TinymlWakeWord::Initialize(AudioCodec* codec, srmodel_list_t* models_list) {
    (void)models_list;
    codec_ = codec;

    if (engine_ == nullptr) {
        engine_ = static_cast<kws_engine_t*>(heap_caps_malloc(sizeof(kws_engine_t), MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT));
        if (engine_ == nullptr) {
            engine_ = static_cast<kws_engine_t*>(malloc(sizeof(kws_engine_t)));
        }
        if (engine_ == nullptr) {
            ESP_LOGE(TAG, "Failed to allocate kws_engine_t (%u B)", (unsigned)sizeof(kws_engine_t));
            return false;
        }
    }
    kws_engine_init(engine_);
    noise_class_idx_ = -1;
    unknown_class_idx_ = -1;
    int num_cls = kws_engine_num_classes();
    for (int i = 0; i < num_cls; i++) {
        const char* cname = kws_engine_class_to_name(i);
        if (cname != nullptr) {
            if (strcmp(cname, "noise") == 0) noise_class_idx_ = i;
            else if (strcmp(cname, "unknown") == 0) unknown_class_idx_ = i;
        }
    }

    if (det_task_ == nullptr) {
        BaseType_t rc = xTaskCreatePinnedToCore(
            [](void* arg) {
                auto* self = static_cast<TinymlWakeWord*>(arg);
                self->DetectionTask();
                vTaskDelete(nullptr);
            },
            "tinyml_kws_det",
            8192,
            this,
            3,
            &det_task_,
            1);
        if (rc != pdPASS) {
            ESP_LOGE(TAG, "Failed to create tinyml_kws_det task");
            return false;
        }
    }

    ESP_LOGI(TAG, "TinyML Full-INT8 WakeWord ready (target='%s', classes=%d, flash=%d B, stride=80ms, wake=%dw>=%.2f/m>=%.2f, stop=%dw>=%.2f)",
             kTargetClass, kws_engine_num_classes(), kws_engine_flash_bytes(),
             kWakeRequiredWins, kWakeConfThreshold, kWakeMinMargin, kCmdRequiredWins, kBargeInStopConfThreshold);
    return true;
}

void TinymlWakeWord::OnWakeWordDetected(std::function<void(const std::string& wake_word)> callback) {
    wake_word_detected_callback_ = std::move(callback);
}

void TinymlWakeWord::SetSpeakingMode(bool speaking) {
    speaking_mode_.store(speaking);
    if (speaking) {
        barge_in_arm_us_.store(esp_timer_get_time() + kBargeInGraceMs * 1000LL);
    }
    std::lock_guard<std::mutex> lock(engine_mutex_);
    prev_hit_class_ = -1;
    prev_hit_cnt_ = 0;
    prev_conf_sum_ = 0.0f;
}

void TinymlWakeWord::Start() {
    running_ = false;
    {
        std::lock_guard<std::mutex> eng_lock(engine_mutex_);
        if (engine_ != nullptr) {
            kws_engine_reset(engine_);
        }
        dc_acc_ = 0;
        dc_init_ = false;
        frame_stride_cnt_ = 0;
        prev_hit_class_ = -1;
        prev_hit_cnt_ = 0;
        prev_conf_sum_ = 0.0f;
        last_cand_log_us_ = 0;
    }
    {
        std::lock_guard<std::mutex> lock(pcm_mutex_);
        pending_pcm_.clear();
    }
    if (speaking_mode_.load()) {
        barge_in_arm_us_.store(esp_timer_get_time() + kBargeInGraceMs * 1000LL);
    }
    {
        std::lock_guard<std::mutex> lock(wake_word_pcm_mutex_);
        wake_word_pcm_.clear();
    }
    running_ = true;
}

void TinymlWakeWord::Stop() {
    running_ = false;
    std::lock_guard<std::mutex> lock(pcm_mutex_);
    pending_pcm_.clear();
}

void TinymlWakeWord::Feed(const std::vector<int16_t>& data) {
    if (!running_ || engine_ == nullptr || data.empty()) {
        return;
    }

    {
        std::lock_guard<std::mutex> lock(pcm_mutex_);
        if (!running_) {
            return;
        }
        if (codec_ != nullptr && codec_->input_channels() == 2) {
            for (size_t i = 0; i < data.size(); i += 2) {
                pending_pcm_.push_back(data[i]);
            }
        } else {
            pending_pcm_.insert(pending_pcm_.end(), data.begin(), data.end());
        }
        while (pending_pcm_.size() > kMaxPendingSamples) {
            pending_pcm_.pop_front();
        }
    }

    if (det_task_ != nullptr) {
        xTaskNotifyGive(det_task_);
    }
}

size_t TinymlWakeWord::GetFeedSize() {
    return KWS_HOP_LEN;
}

void TinymlWakeWord::StoreWakeWordChunk(const int16_t* samples, size_t count) {
    std::lock_guard<std::mutex> lock(wake_word_pcm_mutex_);
    wake_word_pcm_.emplace_back(samples, samples + count);
    while (wake_word_pcm_.size() > kMaxStoredChunks) {
        wake_word_pcm_.pop_front();
    }
}

void TinymlWakeWord::DetectionTask() {
    int16_t chunk[KWS_HOP_LEN];

    while (!destroyed_) {
        ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(100));
        if (destroyed_) {
            break;
        }

        while (running_ && !destroyed_) {
            bool has_chunk = false;
            {
                std::lock_guard<std::mutex> lock(pcm_mutex_);
                if (!running_ || pending_pcm_.size() < KWS_HOP_LEN) {
                    break;
                }
                for (int i = 0; i < KWS_HOP_LEN; i++) {
                    chunk[i] = pending_pcm_.front();
                    pending_pcm_.pop_front();
                }
                has_chunk = true;
            }
            if (!has_chunk) {
                break;
            }

            bool detected = false;
            bool detected_in_speaking = false;
            float detected_avg_conf = 0.0f;
            float detected_infer_ms = 0.0f;
            int detected_peak_rms = 0;
            std::string detected_word;

            {
                std::lock_guard<std::mutex> eng_lock(engine_mutex_);
                if (!running_ || engine_ == nullptr) {
                    break;
                }

                int64_t now_us = esp_timer_get_time();

                // 1-pole DC blocker matching dataset capture (alpha = 1/256)
                int64_t sum_sq = 0;
                for (int i = 0; i < KWS_HOP_LEN; i++) {
                    int32_t s = static_cast<int32_t>(chunk[i]);
                    if (!dc_init_) {
                        dc_acc_ = s << 8;
                        dc_init_ = true;
                    }
                    dc_acc_ += s - (dc_acc_ >> 8);
                    int32_t ac = s - (dc_acc_ >> 8);
                    if (ac > 32767) ac = 32767;
                    if (ac < -32768) ac = -32768;
                    chunk[i] = static_cast<int16_t>(ac);
                    sum_sq += static_cast<int64_t>(ac) * ac;
                }
                int chunk_rms = static_cast<int>(sqrtf(static_cast<float>(sum_sq) / static_cast<float>(KWS_HOP_LEN)));

                bool in_speaking = speaking_mode_.load();
                if (!in_speaking) {
                    StoreWakeWordChunk(chunk, KWS_HOP_LEN);
                }
                kws_engine_push_frame(engine_, chunk, chunk_rms);
                frame_stride_cnt_++;

                if (kws_engine_ready(engine_) && frame_stride_cnt_ >= kInferStrideFrames) {
                    frame_stride_cnt_ = 0;
                    if (in_speaking && now_us < barge_in_arm_us_.load()) {
                        prev_hit_class_ = -1;
                        prev_hit_cnt_ = 0;
                        prev_conf_sum_ = 0.0f;
                        continue;
                    }

                    int peak_rms = kws_engine_window_peak_rms(engine_);
                    int active_frames = kws_engine_window_active_frames(engine_, kActiveFrameRms);
                    int gate_rms = in_speaking ? kBargeInNoiseGateRms : kNoiseGateRms;
                    if (peak_rms < gate_rms || active_frames < kMinActiveFrames) {
                        prev_hit_class_ = -1;
                        prev_hit_cnt_ = 0;
                        prev_conf_sum_ = 0.0f;
                        continue;
                    }

                    kws_result_t res;
                    if (!kws_engine_infer(engine_, &res)) {
                        continue;
                    }

                    int num_cls = kws_engine_num_classes();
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
                    if (noise_class_idx_ >= 0 && noise_class_idx_ < num_cls) {
                        neg_prob_sum += res.probs[noise_class_idx_];
                    }
                    if (unknown_class_idx_ >= 0 && unknown_class_idx_ < num_cls) {
                        neg_prob_sum += res.probs[unknown_class_idx_];
                    }
                    bool is_bg_class = (res.best_class == noise_class_idx_ || res.best_class == unknown_class_idx_);

                    if (!is_bg_class && res.confidence >= 0.55f && (now_us - last_cand_log_us_) >= 500000LL) {
                        last_cand_log_us_ = now_us;
                        ESP_LOGI(TAG, "[KWS_CAND] cand=%s(%.2f) 2nd=%s(%.2f) neg=%.2f margin=%.2f peak=%d act=%d",
                                 res.best_name ? res.best_name : "?", res.confidence,
                                 (second_best_idx >= 0) ? kws_engine_class_to_name(second_best_idx) : "?", second_best_prob,
                                 neg_prob_sum, margin, peak_rms, active_frames);
                    }

                    const char* matched_label = nullptr;
                    int required_wins = kCmdRequiredWins;
                    if (res.best_name != nullptr && !is_bg_class) {
                        bool is_wake = (strcmp(res.best_name, kTargetClass) == 0);
                        bool is_stop = (strcmp(res.best_name, kStopClass) == 0);
                        if (is_wake) {
                            float thresh = in_speaking ? kBargeInWakeConfThreshold : kWakeConfThreshold;
                            if (peak_rms >= kWakeNoiseGateRms && res.confidence >= thresh &&
                                margin >= kWakeMinMargin && neg_prob_sum <= kMaxNegProbSum) {
                                matched_label = kWakeText;
                                required_wins = kWakeRequiredWins;
                            }
                        } else if (in_speaking && is_stop) {
                            if (res.confidence >= kBargeInStopConfThreshold &&
                                margin >= kCmdMinMargin && neg_prob_sum <= kMaxNegProbSum) {
                                matched_label = kStopText;
                                required_wins = kCmdRequiredWins;
                            }
                        }
                    }

                    if (matched_label != nullptr) {
                        if (prev_hit_class_ == res.best_class) {
                            prev_hit_cnt_++;
                            prev_conf_sum_ += res.confidence;
                        } else {
                            prev_hit_class_ = res.best_class;
                            prev_hit_cnt_ = 1;
                            prev_conf_sum_ = res.confidence;
                        }

                        if (prev_hit_cnt_ >= required_wins) {
                            detected_avg_conf = prev_conf_sum_ / static_cast<float>(prev_hit_cnt_);
                            detected_infer_ms = static_cast<float>(res.infer_us) / 1000.0f;
                            detected_peak_rms = peak_rms;
                            detected_in_speaking = in_speaking;
                            prev_hit_class_ = -1;
                            prev_hit_cnt_ = 0;
                            prev_conf_sum_ = 0.0f;
                            last_detect_us_.store(now_us);
                            last_detected_wake_word_ = matched_label;
                            detected_word = last_detected_wake_word_;
                            running_ = false;
                            kws_engine_reset(engine_);
                            detected = true;
                        }
                    } else {
                        prev_hit_class_ = -1;
                        prev_hit_cnt_ = 0;
                        prev_conf_sum_ = 0.0f;
                    }
                }
            }

            if (detected) {
                {
                    std::lock_guard<std::mutex> lock(pcm_mutex_);
                    pending_pcm_.clear();
                }

                if (detected_in_speaking) {
                    ESP_LOGI(TAG, "[NCKH_BARGE_IN] detected='%s' conf=%.2f infer_ms=%.1f peak_rms=%d mode=speaking",
                             detected_word.c_str(), detected_avg_conf, detected_infer_ms, detected_peak_rms);
                } else {
                    ESP_LOGI(TAG, "TinyML Full-INT8 WakeWord detected: '%s' (conf=%.2f, infer=%.1fms, peak_rms=%d)",
                             detected_word.c_str(), detected_avg_conf, detected_infer_ms, detected_peak_rms);
                }

                if (wake_word_detected_callback_) {
                    wake_word_detected_callback_(detected_word);
                }
                break;
            }
        }
    }
}

void TinymlWakeWord::EncodeWakeWordData() {
    const size_t stack_size = 4096 * 7;
    {
        std::lock_guard<std::mutex> lock(wake_word_mutex_);
        wake_word_opus_.clear();
    }
    if (wake_word_encode_task_stack_ == nullptr) {
        wake_word_encode_task_stack_ = static_cast<StackType_t*>(heap_caps_malloc(stack_size, MALLOC_CAP_SPIRAM));
        assert(wake_word_encode_task_stack_ != nullptr);
    }
    if (wake_word_encode_task_buffer_ == nullptr) {
        wake_word_encode_task_buffer_ = static_cast<StaticTask_t*>(heap_caps_malloc(sizeof(StaticTask_t), MALLOC_CAP_INTERNAL));
        assert(wake_word_encode_task_buffer_ != nullptr);
    }

    wake_word_encode_task_ = xTaskCreateStatic([](void* arg) {
        auto* self = static_cast<TinymlWakeWord*>(arg);
        {
            auto start_time = esp_timer_get_time();

            std::deque<std::vector<int16_t>> pcm_snapshot;
            {
                std::lock_guard<std::mutex> lock(self->wake_word_pcm_mutex_);
                pcm_snapshot.swap(self->wake_word_pcm_);
            }

            esp_opus_enc_config_t opus_enc_cfg = AS_OPUS_ENC_CONFIG();
            void* encoder_handle = nullptr;
            auto ret = esp_opus_enc_open(&opus_enc_cfg, sizeof(esp_opus_enc_config_t), &encoder_handle);
            if (encoder_handle == nullptr) {
                ESP_LOGE(TAG, "Failed to create audio encoder, error code: %d", ret);
                std::lock_guard<std::mutex> lock(self->wake_word_mutex_);
                self->wake_word_opus_.push_back(std::vector<uint8_t>());
                self->wake_word_cv_.notify_all();
                vTaskDelete(nullptr);
                return;
            }

            int frame_size = 0;
            int outbuf_size = 0;
            esp_opus_enc_get_frame_size(encoder_handle, &frame_size, &outbuf_size);
            frame_size = frame_size / static_cast<int>(sizeof(int16_t));

            int packets = 0;
            std::vector<int16_t> in_buffer;
            esp_audio_enc_in_frame_t in = {};
            esp_audio_enc_out_frame_t out = {};
            for (auto& pcm : pcm_snapshot) {
                if (in_buffer.empty()) {
                    in_buffer = std::move(pcm);
                } else {
                    in_buffer.reserve(in_buffer.size() + pcm.size());
                    in_buffer.insert(in_buffer.end(), pcm.begin(), pcm.end());
                }
                while (static_cast<int>(in_buffer.size()) >= frame_size) {
                    std::vector<uint8_t> opus_buf(outbuf_size);
                    in.buffer = reinterpret_cast<uint8_t*>(in_buffer.data());
                    in.len = static_cast<uint32_t>(frame_size * sizeof(int16_t));
                    out.buffer = opus_buf.data();
                    out.len = outbuf_size;
                    out.encoded_bytes = 0;
                    ret = esp_opus_enc_process(encoder_handle, &in, &out);
                    if (ret == ESP_AUDIO_ERR_OK) {
                        std::lock_guard<std::mutex> lock(self->wake_word_mutex_);
                        self->wake_word_opus_.emplace_back(opus_buf.data(), opus_buf.data() + out.encoded_bytes);
                        self->wake_word_cv_.notify_all();
                        packets++;
                    } else {
                        ESP_LOGE(TAG, "Failed to encode audio, error code: %d", ret);
                    }
                    in_buffer.erase(in_buffer.begin(), in_buffer.begin() + frame_size);
                }
            }

            esp_opus_enc_close(encoder_handle);
            auto end_time = esp_timer_get_time();
            ESP_LOGI(TAG, "Encoded TinyML wake word opus %d packets in %ld ms",
                     packets, static_cast<long>((end_time - start_time) / 1000));

            std::lock_guard<std::mutex> lock(self->wake_word_mutex_);
            self->wake_word_opus_.push_back(std::vector<uint8_t>());
            self->wake_word_cv_.notify_all();
        }
        vTaskDelete(nullptr);
    }, "encode_wake_word", stack_size, this, 2, wake_word_encode_task_stack_, wake_word_encode_task_buffer_);
}

bool TinymlWakeWord::GetWakeWordOpus(std::vector<uint8_t>& opus) {
    std::unique_lock<std::mutex> lock(wake_word_mutex_);
    wake_word_cv_.wait(lock, [this]() {
        return !wake_word_opus_.empty();
    });
    opus.swap(wake_word_opus_.front());
    wake_word_opus_.pop_front();
    return !opus.empty();
}
