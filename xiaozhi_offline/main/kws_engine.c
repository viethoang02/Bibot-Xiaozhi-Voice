#include "kws_engine.h"
#include "kws_model_int8.h"

#include <math.h>
#include <string.h>
#include "esp_timer.h"

_Static_assert(KWS_NUM_CLASSES <= KWS_MAX_CLASSES, "KWS_NUM_CLASSES exceeds KWS_MAX_CLASSES");

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

static inline int8_t clamp_i8(long v, int lo, int hi) {
    if (v < lo) return (int8_t)lo;
    if (v > hi) return (int8_t)hi;
    return (int8_t)v;
}

void kws_engine_init(kws_engine_t *eng) {
    if (!eng) return;
    memset(eng, 0, sizeof(*eng));

    const int n = KWS_N_FFT;
    int bits = 0;
    while ((1 << bits) < n) bits++;

    for (int i = 0; i < n; i++) {
        int r = 0;
        for (int b = 0; b < bits; b++) {
            if (i & (1 << b)) {
                r |= 1 << (bits - 1 - b);
            }
        }
        eng->bitrev[i] = (uint16_t)r;
    }

    for (int k = 0; k < n / 2; k++) {
        float angle = -2.0f * (float)M_PI * (float)k / (float)n;
        eng->cos_tbl[k] = cosf(angle);
        eng->sin_tbl[k] = sinf(angle);
    }

    kws_engine_reset(eng);
}

void kws_engine_reset(kws_engine_t *eng) {
    if (!eng) return;
    memset(eng->pcm_tail, 0, sizeof(eng->pcm_tail));
    memset(eng->mel_ring, 0, sizeof(eng->mel_ring));
    memset(eng->rms_ring, 0, sizeof(eng->rms_ring));
    eng->write_idx = 0;
    eng->frames_filled = 0;
}

static void fft_512_real_power(kws_engine_t *eng) {
    const int n = KWS_N_FFT;

    for (int i = 0; i < n; i++) {
        uint16_t j = eng->bitrev[i];
        if (i < (int)j) {
            float tr = eng->fft_re[i];
            eng->fft_re[i] = eng->fft_re[j];
            eng->fft_re[j] = tr;
            float ti = eng->fft_im[i];
            eng->fft_im[i] = eng->fft_im[j];
            eng->fft_im[j] = ti;
        }
    }

    for (int len = 2; len <= n; len <<= 1) {
        int half = len >> 1;
        int tw_step = n / len;
        for (int i = 0; i < n; i += len) {
            for (int j = 0; j < half; j++) {
                float wr = eng->cos_tbl[j * tw_step];
                float wi = eng->sin_tbl[j * tw_step];
                int idx_a = i + j;
                int idx_b = idx_a + half;
                float br = eng->fft_re[idx_b];
                float bi = eng->fft_im[idx_b];
                float tr = wr * br - wi * bi;
                float ti = wr * bi + wi * br;
                eng->fft_re[idx_b] = eng->fft_re[idx_a] - tr;
                eng->fft_im[idx_b] = eng->fft_im[idx_a] - ti;
                eng->fft_re[idx_a] += tr;
                eng->fft_im[idx_a] += ti;
            }
        }
    }

    for (int k = 0; k < KWS_N_BINS; k++) {
        float re = eng->fft_re[k];
        float im = eng->fft_im[k];
        eng->power[k] = re * re + im * im;
    }
}

void kws_engine_push_frame(kws_engine_t *eng, const int16_t *pcm320, int chunk_rms) {
    if (!eng || !pcm320) return;

    for (int i = 0; i < KWS_OVERLAP_LEN; i++) {
        eng->fft_re[i] = eng->pcm_tail[i] * kws_hann_win[i];
        eng->fft_im[i] = 0.0f;
    }
    for (int i = 0; i < KWS_HOP_LEN; i++) {
        float s = (float)pcm320[i] / 32768.0f;
        int win_idx = KWS_OVERLAP_LEN + i;
        eng->fft_re[win_idx] = s * kws_hann_win[win_idx];
        eng->fft_im[win_idx] = 0.0f;
        if (i >= KWS_HOP_LEN - KWS_OVERLAP_LEN) {
            eng->pcm_tail[i - (KWS_HOP_LEN - KWS_OVERLAP_LEN)] = s;
        }
    }

    fft_512_real_power(eng);

    int slot = eng->write_idx;
    for (int m = 0; m < KWS_N_MELS; m++) {
        uint16_t s = kws_mel_start[m];
        uint16_t cnt = kws_mel_count[m];
        uint16_t off = kws_mel_offset[m];
        float mel = 0.0f;
        for (uint16_t c = 0; c < cnt; c++) {
            mel += eng->power[s + c] * kws_mel_weights[off + c];
        }
        eng->mel_ring[slot][m] = logf(mel + 1e-6f);
    }

    eng->rms_ring[slot] = chunk_rms;
    eng->write_idx = (slot + 1) % KWS_N_FRAMES;
    if (eng->frames_filled < KWS_N_FRAMES) {
        eng->frames_filled++;
    }
}

bool kws_engine_ready(const kws_engine_t *eng) {
    return eng && (eng->frames_filled >= KWS_N_FRAMES);
}

int kws_engine_window_peak_rms(const kws_engine_t *eng) {
    if (!eng) return 0;
    int n = (eng->frames_filled < KWS_N_FRAMES) ? eng->frames_filled : KWS_N_FRAMES;
    int peak = 0;
    for (int i = 0; i < n; i++) {
        if (eng->rms_ring[i] > peak) {
            peak = eng->rms_ring[i];
        }
    }
    return peak;
}

int kws_engine_window_active_frames(const kws_engine_t *eng, int rms_thresh) {
    if (!eng) return 0;
    int n = (eng->frames_filled < KWS_N_FRAMES) ? eng->frames_filled : KWS_N_FRAMES;
    int cnt = 0;
    for (int i = 0; i < n; i++) {
        if (eng->rms_ring[i] >= rms_thresh) {
            cnt++;
        }
    }
    return cnt;
}

static int conv1d_int8_relu_requant(
    const int8_t *in_q, int c_in, int t_in, float s_in,
    const int8_t *w_q, const float *w_scale, const float *bias,
    int c_out, int k_size, int stride, int pad, int groups,
    float s_out, int8_t *out_q) {

    const int t_out = (t_in + 2 * pad - k_size) / stride + 1;
    const float inv_s_out = 1.0f / s_out;

    if (groups == 1) {
        for (int oc = 0; oc < c_out; oc++) {
            const int8_t *w_oc = w_q + oc * c_in * k_size;
            const float mult = s_in * w_scale[oc];
            const float b_oc = bias[oc];
            int8_t *out_oc = out_q + oc * t_out;

            for (int t = 0; t < t_out; t++) {
                int32_t acc = 0;
                int t_base = t * stride - pad;
                for (int ic = 0; ic < c_in; ic++) {
                    const int8_t *in_ic = in_q + ic * t_in;
                    const int8_t *w_ic = w_oc + ic * k_size;
                    for (int k = 0; k < k_size; k++) {
                        int ti = t_base + k;
                        if (ti >= 0 && ti < t_in) {
                            acc += (int32_t)in_ic[ti] * (int32_t)w_ic[k];
                        }
                    }
                }
                float val = (float)acc * mult + b_oc;
                if (val <= 0.0f) {
                    out_oc[t] = 0;
                } else {
                    out_oc[t] = clamp_i8(lrintf(val * inv_s_out), 0, 127);
                }
            }
        }
    } else {
        for (int c = 0; c < c_out; c++) {
            const int8_t *in_c = in_q + c * t_in;
            const int8_t *w_c = w_q + c * k_size;
            const float mult = s_in * w_scale[c];
            const float b_c = bias[c];
            int8_t *out_c = out_q + c * t_out;

            for (int t = 0; t < t_out; t++) {
                int32_t acc = 0;
                int t_base = t * stride - pad;
                for (int k = 0; k < k_size; k++) {
                    int ti = t_base + k;
                    if (ti >= 0 && ti < t_in) {
                        acc += (int32_t)in_c[ti] * (int32_t)w_c[k];
                    }
                }
                float val = (float)acc * mult + b_c;
                if (val <= 0.0f) {
                    out_c[t] = 0;
                } else {
                    out_c[t] = clamp_i8(lrintf(val * inv_s_out), 0, 127);
                }
            }
        }
    }
    return t_out;
}

bool kws_engine_infer(kws_engine_t *eng, kws_result_t *out) {
    if (!eng || !out || !kws_engine_ready(eng)) return false;

    int64_t t0 = esp_timer_get_time();

    float win_mean = 0.0f;
#if defined(KWS_USE_WINDOW_CMN) && KWS_USE_WINDOW_CMN
    double sum_mel = 0.0;
    for (int f = 0; f < KWS_N_FRAMES; f++) {
        for (int m = 0; m < KWS_N_MELS; m++) {
            sum_mel += (double)eng->mel_ring[f][m];
        }
    }
    win_mean = (float)(sum_mel / (double)(KWS_N_FRAMES * KWS_N_MELS));
#endif

    // Unpack circular [KWS_N_FRAMES][KWS_N_MELS] -> channel-first [KWS_N_MELS][KWS_N_FRAMES]
    const float inv_s_in = 1.0f / kws_act_scales[0];
    int start = eng->write_idx;
    for (int t = 0; t < KWS_N_FRAMES; t++) {
        int ring_t = (start + t) % KWS_N_FRAMES;
        for (int m = 0; m < KWS_N_MELS; m++) {
            float lmel = eng->mel_ring[ring_t][m] - win_mean;
            float norm = (lmel - kws_feat_mean[m]) / kws_feat_std[m];
            eng->act_a[m * KWS_N_FRAMES + t] = clamp_i8(lrintf(norm * inv_s_in), -127, 127);
        }
    }

    int t = KWS_N_FRAMES;
    t = conv1d_int8_relu_requant(
        eng->act_a, KWS_N_MELS, t, kws_act_scales[0],
        kws_conv1_w, kws_conv1_scale, kws_conv1_bias,
        32, 5, 2, 2, 1, kws_act_scales[1], eng->act_b);

    t = conv1d_int8_relu_requant(
        eng->act_b, 32, t, kws_act_scales[1],
        kws_dw2_w, kws_dw2_scale, kws_dw2_bias,
        32, 3, 2, 1, 32, kws_act_scales[2], eng->act_a);

    t = conv1d_int8_relu_requant(
        eng->act_a, 32, t, kws_act_scales[2],
        kws_pw2_w, kws_pw2_scale, kws_pw2_bias,
        48, 1, 1, 0, 1, kws_act_scales[3], eng->act_b);

    t = conv1d_int8_relu_requant(
        eng->act_b, 48, t, kws_act_scales[3],
        kws_dw3_w, kws_dw3_scale, kws_dw3_bias,
        48, 3, 2, 1, 48, kws_act_scales[4], eng->act_a);

    t = conv1d_int8_relu_requant(
        eng->act_a, 48, t, kws_act_scales[4],
        kws_pw3_w, kws_pw3_scale, kws_pw3_bias,
        64, 1, 1, 0, 1, kws_act_scales[5], eng->act_b);

    int8_t avg_q[64];
    for (int c = 0; c < 64; c++) {
        int32_t sum = 0;
        const int8_t *ch = eng->act_b + c * t;
        for (int i = 0; i < t; i++) {
            sum += (int32_t)ch[i];
        }
        avg_q[c] = (int8_t)((sum + (t / 2)) / t);
    }

    float logits[KWS_NUM_CLASSES];
    float max_logit = -1e30f;
    const float s_pw3 = kws_act_scales[5];
    for (int oc = 0; oc < KWS_NUM_CLASSES; oc++) {
        int32_t acc = 0;
        const int8_t *w_fc = kws_fc_w + oc * 64;
        for (int c = 0; c < 64; c++) {
            acc += (int32_t)avg_q[c] * (int32_t)w_fc[c];
        }
        float v = (float)acc * (s_pw3 * kws_fc_scale[oc]) + kws_fc_bias[oc];
        logits[oc] = v;
        if (v > max_logit) max_logit = v;
    }

    float sum_exp = 0.0f;
    for (int oc = 0; oc < KWS_NUM_CLASSES; oc++) {
        float e = expf(logits[oc] - max_logit);
        out->probs[oc] = e;
        sum_exp += e;
    }

    int best = 0;
    float best_p = 0.0f;
    float inv_sum = (sum_exp > 0.0f) ? (1.0f / sum_exp) : 0.0f;
    for (int oc = 0; oc < KWS_NUM_CLASSES; oc++) {
        float p = out->probs[oc] * inv_sum;
        out->probs[oc] = p;
        if (p > best_p) {
            best_p = p;
            best = oc;
        }
    }

    out->best_class = best;
    out->best_name = KWS_CLASS_NAMES[best];
    out->confidence = best_p;
    out->infer_us = esp_timer_get_time() - t0;
    return true;
}

const char *kws_engine_class_to_name(int idx) {
    if (idx < 0 || idx >= KWS_NUM_CLASSES) return "unknown";
    return KWS_CLASS_NAMES[idx];
}

int kws_engine_num_classes(void) {
    return KWS_NUM_CLASSES;
}

int kws_engine_flash_bytes(void) {
    return KWS_FLASH_BYTES;
}
