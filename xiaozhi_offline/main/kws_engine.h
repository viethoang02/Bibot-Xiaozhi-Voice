#ifndef __KWS_ENGINE_H__
#define __KWS_ENGINE_H__

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define KWS_HOP_LEN      320
#define KWS_N_FFT        512
#define KWS_N_BINS       257
#define KWS_N_MELS       20
#define KWS_N_FRAMES     59
#define KWS_MAX_CLASSES  16
#define KWS_OVERLAP_LEN  (KWS_N_FFT - KWS_HOP_LEN)
#define KWS_ACT_BUF_SIZE 1280

typedef struct {
    int best_class;
    const char *best_name;
    float confidence;
    float probs[KWS_MAX_CLASSES];
    int64_t infer_us;
} kws_result_t;

typedef struct {
    float pcm_tail[KWS_OVERLAP_LEN];
    float fft_re[KWS_N_FFT];
    float fft_im[KWS_N_FFT];
    float power[KWS_N_BINS];
    float cos_tbl[KWS_N_FFT / 2];
    float sin_tbl[KWS_N_FFT / 2];
    uint16_t bitrev[KWS_N_FFT];

    float mel_ring[KWS_N_FRAMES][KWS_N_MELS];
    int rms_ring[KWS_N_FRAMES];
    int write_idx;
    int frames_filled;

    int8_t act_a[KWS_ACT_BUF_SIZE];
    int8_t act_b[KWS_ACT_BUF_SIZE];
} kws_engine_t;

void kws_engine_init(kws_engine_t *eng);
void kws_engine_reset(kws_engine_t *eng);
void kws_engine_push_frame(kws_engine_t *eng, const int16_t *pcm320, int chunk_rms);
bool kws_engine_ready(const kws_engine_t *eng);
int kws_engine_window_peak_rms(const kws_engine_t *eng);
int kws_engine_window_active_frames(const kws_engine_t *eng, int rms_thresh);
bool kws_engine_infer(kws_engine_t *eng, kws_result_t *out);
const char *kws_engine_class_to_name(int idx);
int kws_engine_num_classes(void);
int kws_engine_flash_bytes(void);

#ifdef __cplusplus
}
#endif

#endif /* __KWS_ENGINE_H__ */
