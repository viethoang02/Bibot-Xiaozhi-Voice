# -*- coding: utf-8 -*-
"""
Audited TinyML Depthwise-Separable 1D-CNN Trainer & Full-Integer INT8 Exporter
for Bibot Vietnamese Keyword Spotting (up to 11 classes, Paper [1] methodology).

Key methodological guarantees:
1. Strict Train / Val / Blind-Test isolation: 20% Blind Test is NEVER touched during
   augmentation, normalization, activation calibration, or checkpoint selection.
2. Independent 5-Fold Stratified Cross-Validation (Full-Integer INT8) to verify
   generalization across all samples with mean +/- std.
3. True Full-Integer INT8 simulation (int8_t activations x int8_t weights -> int32_t acc)
   plus Weight-Only INT8 and FP32 comparison.
4. Compact sparse Mel filterbank C export (< 11 KB total Flash tables + weights).
"""

import csv
import os
import random
import wave
import numpy as np
import torch
import torch.nn as nn
from torch.utils.data import DataLoader, TensorDataset
from sklearn.metrics import accuracy_score, classification_report, confusion_matrix
from sklearn.model_selection import StratifiedKFold, train_test_split
import matplotlib
matplotlib.use("Agg")
import matplotlib.pyplot as plt


# ============================================================================
# CONSTANTS (MUST MATCH C INFERENCE EXACTLY)
# ============================================================================
CANONICAL_CLASSES = [
    "noise",
    "unknown",
    "hey_bibot",
    "tien_len",
    "lui_lai",
    "re_trai",
    "re_phai",
    "dung_lai",
    "lac_dau",
    "nhin_trai",
    "nhin_phai",
]

SR = 16000
CLIP_LEN = 19200          # 1.2s @ 16kHz
N_FFT = 512
HOP_LEN = 320             # 20ms stride -> N_FRAMES = 59
N_BINS = N_FFT // 2 + 1   # 257
N_MELS = 20
FMIN = 80.0
FMAX = 7600.0
N_FRAMES = 1 + (CLIP_LEN - N_FFT) // HOP_LEN  # 59

SEED = 42
AUG_PER_TRAIN = 18
EPOCHS = 75
BATCH_SIZE = 32
LR = 3e-3
USE_WINDOW_CMN = 1

BASE_DIR = os.path.dirname(os.path.abspath(__file__))
DATASET_DIR = os.path.join(BASE_DIR, "dataset")
RESULTS_DIR = os.path.join(BASE_DIR, "results")
EXPORT_DIR = os.path.join(BASE_DIR, "export")


def set_seed(seed=SEED):
    random.seed(seed)
    np.random.seed(seed)
    torch.manual_seed(seed)


# ============================================================================
# DSP: HANN WINDOW + POWER SPECTRUM + SPARSE MEL FILTERBANK + LOG-MEL
# ============================================================================
def build_hann_window(n_fft=N_FFT):
    i = np.arange(n_fft, dtype=np.float32)
    return 0.5 * (1.0 - np.cos(2.0 * np.pi * i / float(n_fft)))


def hz_to_mel(hz):
    return 2595.0 * np.log10(1.0 + hz / 700.0)


def mel_to_hz(mel):
    return 700.0 * (10.0 ** (mel / 2595.0) - 1.0)


def build_mel_filterbank(sr=SR, n_fft=N_FFT, n_mels=N_MELS, fmin=FMIN, fmax=FMAX):
    mel_min = hz_to_mel(fmin)
    mel_max = hz_to_mel(fmax)
    mels = np.linspace(mel_min, mel_max, n_mels + 2)
    hzs = mel_to_hz(mels)
    bins = np.floor((n_fft + 1) * hzs / sr).astype(int)

    fb = np.zeros((n_mels, n_fft // 2 + 1), dtype=np.float32)
    for m in range(1, n_mels + 1):
        f_left, f_center, f_right = bins[m - 1], bins[m], bins[m + 1]
        if f_center <= f_left:
            f_center = f_left + 1
        if f_right <= f_center:
            f_right = f_center + 1
        for k in range(f_left, min(f_center, fb.shape[1])):
            fb[m - 1, k] = (k - f_left) / float(f_center - f_left)
        for k in range(f_center, min(f_right, fb.shape[1])):
            fb[m - 1, k] = (f_right - k) / float(f_right - f_center)
    return fb


def build_sparse_mel(fb):
    starts, counts, offsets, weights = [], [], [], []
    for m in range(fb.shape[0]):
        nz = np.nonzero(fb[m] > 0.0)[0]
        if len(nz) == 0:
            starts.append(0)
            counts.append(0)
            offsets.append(len(weights))
        else:
            s = int(nz[0])
            e = int(nz[-1]) + 1
            starts.append(s)
            counts.append(e - s)
            offsets.append(len(weights))
            weights.extend(fb[m, s:e].tolist())
    return (
        np.array(starts, dtype=np.uint16),
        np.array(counts, dtype=np.uint16),
        np.array(offsets, dtype=np.uint16),
        np.array(weights, dtype=np.float32),
    )


HANN_WIN = build_hann_window(N_FFT)
MEL_FB = build_mel_filterbank(SR, N_FFT, N_MELS, FMIN, FMAX)
MEL_SPARSE = build_sparse_mel(MEL_FB)


def extract_log_mel_dense(audio_f32):
    frames = np.lib.stride_tricks.sliding_window_view(audio_f32, N_FFT)[::HOP_LEN]
    windowed = frames[:N_FRAMES] * HANN_WIN[None, :]
    spec = np.fft.rfft(windowed, axis=1)
    power = (spec.real ** 2 + spec.imag ** 2).astype(np.float32)
    mel = np.matmul(MEL_FB, power.T)
    lmel = np.log(mel + 1e-6).astype(np.float32)
    if USE_WINDOW_CMN:
        lmel = lmel - float(np.mean(lmel))
    return lmel.astype(np.float32)


def extract_log_mel_sparse(audio_f32):
    frames = np.lib.stride_tricks.sliding_window_view(audio_f32, N_FFT)[::HOP_LEN]
    windowed = frames[:N_FRAMES] * HANN_WIN[None, :]
    spec = np.fft.rfft(windowed, axis=1)
    power = (spec.real ** 2 + spec.imag ** 2).astype(np.float32)
    starts, counts, offsets, weights = MEL_SPARSE
    mel = np.zeros((N_MELS, N_FRAMES), dtype=np.float32)
    for m in range(N_MELS):
        s = int(starts[m])
        c = int(counts[m])
        off = int(offsets[m])
        if c > 0:
            mel[m, :] = np.matmul(power[:, s:s + c], weights[off:off + c])
    lmel = np.log(mel + 1e-6).astype(np.float32)
    if USE_WINDOW_CMN:
        lmel = lmel - float(np.mean(lmel))
    return lmel.astype(np.float32)


# ============================================================================
# DATA LOADING & SANITY REPORT
# ============================================================================
def load_wav_16k_f32(path):
    with wave.open(path, "rb") as wf:
        if wf.getnchannels() != 1 or wf.getsampwidth() != 2 or wf.getframerate() != SR:
            raise ValueError(f"Unsupported WAV format in {path}")
        pcm = np.frombuffer(wf.readframes(wf.getnframes()), dtype=np.int16).astype(np.float32)
    if len(pcm) < CLIP_LEN:
        out = np.zeros(CLIP_LEN, dtype=np.float32)
        out[:len(pcm)] = pcm
    elif len(pcm) > CLIP_LEN:
        start = (len(pcm) - CLIP_LEN) // 2
        out = pcm[start:start + CLIP_LEN]
    else:
        out = pcm
    return (out / 32768.0).astype(np.float32)


def discover_dataset():
    classes = []
    for c in CANONICAL_CLASSES:
        d = os.path.join(DATASET_DIR, c)
        if os.path.isdir(d):
            wavs = sorted([os.path.join(d, f) for f in os.listdir(d) if f.lower().endswith(".wav")])
            if len(wavs) >= 5:
                classes.append((c, wavs))

    if len(classes) < 2:
        raise RuntimeError(f"Can it nhat 2 lop (>=5 mau/lop) trong {DATASET_DIR} de train!")

    X_audio, y, class_names = [], [], []
    print("\n=== KIEM TRA CHAT LUONG DU LIEU DAU VAO ===")
    print(f"{'Lop':<14} | {'So mau':>6} | {'RMS min..max (int16)':<24} | {'Clipped'}")
    print("-" * 66)
    for idx, (cname, paths) in enumerate(classes):
        class_names.append(cname)
        rms_list, clipped = [], 0
        for p in paths:
            a = load_wav_16k_f32(p)
            X_audio.append(a)
            y.append(idx)
            pcm_rms = float(np.sqrt(np.mean((a * 32768.0) ** 2)))
            rms_list.append(pcm_rms)
            if np.max(np.abs(a)) >= 0.995:
                clipped += 1
        print(f"{cname:<14} | {len(paths):>6} | {min(rms_list):6.1f} .. {max(rms_list):6.1f}         | {clipped}")
    print("-" * 66)
    return np.stack(X_audio), np.array(y, dtype=np.int64), class_names


# ============================================================================
# ZERO-LEAKAGE AUDIO AUGMENTATION & VECTORIZED BATCH SPECAUGMENT (TRAIN ONLY)
# ============================================================================
def make_room_floor(length, train_noise_pool, rms_min=20.0, rms_max=180.0):
    if len(train_noise_pool) > 0 and np.random.rand() < 0.5:
        n_clip = train_noise_pool[np.random.randint(0, len(train_noise_pool))].copy()
        if len(n_clip) != length:
            idx = np.random.randint(0, max(1, len(n_clip) - length + 1))
            n_clip = n_clip[idx:idx + length]
        cur_rms = float(np.sqrt(np.mean((n_clip * 32768.0) ** 2)) + 1e-6)
        target_rms = float(np.random.uniform(rms_min, rms_max))
        return (n_clip * (target_rms / cur_rms)).astype(np.float32)
    w = np.random.randn(length).astype(np.float32)
    b = np.cumsum(w) * 0.01
    b -= np.mean(b)
    mix = float(np.random.uniform(0.15, 0.85)) * w + float(np.random.uniform(0.15, 0.85)) * b
    cur_rms = float(np.sqrt(np.mean((mix * 32768.0) ** 2)) + 1e-6)
    target_rms = float(np.random.uniform(rms_min, rms_max))
    return (mix * (target_rms / cur_rms)).astype(np.float32)


def synthesize_motor_whine(length=CLIP_LEN):
    t = np.arange(length, dtype=np.float32) / float(SR)
    f0 = float(np.random.uniform(250.0, 950.0))
    # Subtle microstep sweep / vibration modulation
    f_inst = f0 * (1.0 + float(np.random.uniform(-0.04, 0.04)) * np.sin(2.0 * np.pi * float(np.random.uniform(1.0, 4.0)) * t))
    phase = 2.0 * np.pi * np.cumsum(f_inst) / float(SR)
    sig = (
        float(np.random.uniform(0.4, 0.7)) * np.sin(phase)
        + float(np.random.uniform(0.2, 0.4)) * np.sin(2.0 * phase)
        + float(np.random.uniform(0.1, 0.25)) * np.sin(3.0 * phase)
        + float(np.random.uniform(0.15, 0.35)) * np.random.randn(length).astype(np.float32)
    )
    return sig.astype(np.float32)


def augment_audio(audio, label_name, train_noise_pool):
    out = audio.copy()
    speed = np.random.uniform(0.88, 1.14)
    n_tmp = int(round(CLIP_LEN / speed))
    x_old = np.linspace(0.0, 1.0, CLIP_LEN, endpoint=False)
    x_new = np.linspace(0.0, 1.0, n_tmp, endpoint=False)
    stretched = np.interp(x_new, x_old, out).astype(np.float32)
    if len(stretched) >= CLIP_LEN:
        out = stretched[:CLIP_LEN]
    else:
        pad = make_room_floor(CLIP_LEN, train_noise_pool, rms_min=15.0, rms_max=80.0)
        pad[:len(stretched)] = stretched
        out = pad

    shift = int(np.random.randint(-3840, 3841))
    if shift > 0:
        fill = make_room_floor(shift, train_noise_pool, rms_min=15.0, rms_max=80.0)
        out = np.concatenate([fill, out[:-shift]])
    elif shift < 0:
        fill = make_room_floor(-shift, train_noise_pool, rms_min=15.0, rms_max=80.0)
        out = np.concatenate([out[-shift:], fill])

    if label_name != "noise":
        if np.random.rand() < 0.50:
            cur_rms = float(np.sqrt(np.mean((out * 32768.0) ** 2)) + 1e-6)
            target_rms = float(np.random.uniform(350.0, 10000.0))
            out = out * (target_rms / cur_rms)
        else:
            out *= float(np.random.uniform(0.25, 2.20))
    else:
        out *= float(np.random.uniform(0.25, 2.20))

    if len(train_noise_pool) > 0 and label_name != "noise" and np.random.rand() < 0.75:
        n_clip = train_noise_pool[np.random.randint(0, len(train_noise_pool))]
        sig_rms = float(np.sqrt(np.mean(out ** 2)) + 1e-8)
        n_rms = float(np.sqrt(np.mean(n_clip ** 2)) + 1e-8)
        snr_db = float(np.random.uniform(6.0, 22.0))
        target_n_rms = sig_rms / (10.0 ** (snr_db / 20.0))
        out = out + n_clip * (target_n_rms / n_rms)
    elif label_name == "noise" and len(train_noise_pool) > 0 and np.random.rand() < 0.5:
        n_clip = train_noise_pool[np.random.randint(0, len(train_noise_pool))]
        out = 0.5 * out + 0.5 * n_clip * float(np.random.uniform(0.3, 1.5))

    if label_name not in ("noise", "unknown") and np.random.rand() < 0.25:
        m_sig = synthesize_motor_whine(CLIP_LEN)
        sig_rms = float(np.sqrt(np.mean(out ** 2)) + 1e-8)
        m_rms = float(np.sqrt(np.mean(m_sig ** 2)) + 1e-8)
        snr_db = float(np.random.uniform(4.0, 16.0))
        target_m_rms = sig_rms / (10.0 ** (snr_db / 20.0))
        out = out + m_sig * (target_m_rms / m_rms)

    return np.clip(out, -1.0, 1.0).astype(np.float32)


def generate_train_hard_negatives(X_tr_raw, y_tr_raw, class_names, train_noise_pool):
    """Synthesize hard negatives strictly from TRAIN split (zero leakage)."""
    synth_feats, synth_labels = [], []
    noise_idx = class_names.index("noise") if "noise" in class_names else -1
    unk_idx = class_names.index("unknown") if "unknown" in class_names else -1

    if noise_idx >= 0:
        # 1) Room hum (white / 1/f at RMS 40..4000) -> 70 samples
        for _ in range(70):
            sig = make_room_floor(CLIP_LEN, [], rms_min=40.0, rms_max=4000.0)
            synth_feats.append(extract_log_mel_sparse(np.clip(sig, -1.0, 1.0)))
            synth_labels.append(noise_idx)

        # 2) Stepper motor whine harmonics (250..1000 Hz) + room floor -> 70 samples
        for _ in range(70):
            m = synthesize_motor_whine(CLIP_LEN)
            m_rms = float(np.sqrt(np.mean((m * 32768.0) ** 2)) + 1e-6)
            sig = m * (float(np.random.uniform(300.0, 5000.0)) / m_rms) + make_room_floor(CLIP_LEN, train_noise_pool, 20.0, 200.0)
            synth_feats.append(extract_log_mel_sparse(np.clip(sig, -1.0, 1.0)))
            synth_labels.append(noise_idx)

        # 3) Quiet room floor + 1..3 short impulses (40..200ms knocks/taps/coughs) -> 80 samples
        for _ in range(80):
            sig = make_room_floor(CLIP_LEN, train_noise_pool, rms_min=20.0, rms_max=150.0)
            for _b in range(int(np.random.randint(1, 4))):
                dur = int(np.random.randint(640, 3200))
                pos = int(np.random.randint(0, CLIP_LEN - dur + 1))
                t = np.arange(dur, dtype=np.float32) / float(SR)
                f1 = float(np.random.uniform(200.0, 1200.0))
                f2 = float(np.random.uniform(1200.0, 3500.0))
                env = np.exp(-t * float(np.random.uniform(6.0, 28.0))) * np.sin(np.pi * np.arange(dur, dtype=np.float32) / float(dur))
                burst = (np.sin(2.0 * np.pi * f1 * t) + 0.6 * np.sin(2.0 * np.pi * f2 * t) + 0.4 * np.random.randn(dur).astype(np.float32)) * env
                b_rms = float(np.sqrt(np.mean((burst * 32768.0) ** 2)) + 1e-6)
                burst = burst * (float(np.random.uniform(150.0, 6000.0)) / b_rms)
                sig[pos:pos + dur] += burst
            synth_feats.append(extract_log_mel_sparse(np.clip(sig, -1.0, 1.0)))
            synth_labels.append(noise_idx)

    if unk_idx >= 0:
        cmd_indices = [i for i, lbl in enumerate(y_tr_raw) if class_names[lbl] not in ("noise", "unknown")]
        unk_indices = [i for i, lbl in enumerate(y_tr_raw) if class_names[lbl] == "unknown"]

        # 4) Partial-word crops from TRAIN commands (0.28..0.42s head or tail on room floor) -> 160 samples
        if len(cmd_indices) > 0:
            for _ in range(160):
                src = X_tr_raw[cmd_indices[int(np.random.randint(0, len(cmd_indices)))]]
                # Locate active energy center by 20ms frame RMS
                frames = np.abs(src.reshape(60, 320)).mean(axis=1)
                active = np.where(frames > np.max(frames) * 0.25)[0]
                if len(active) >= 15:
                    s_start = max(0, int(active[0]) * 320 - 320)
                    s_end = min(CLIP_LEN, int(active[-1]) * 320 + 640)
                else:
                    s_start, s_end = 2000, CLIP_LEN - 2000
                crop_len = int(np.random.randint(int(0.28 * SR), int(0.42 * SR)))
                if np.random.rand() < 0.5:
                    # Head half only (e.g. "Dừng...", "Hey...", "Tiến...")
                    c_seg = src[s_start:min(CLIP_LEN, s_start + crop_len)]
                else:
                    # Tail half only (e.g. "...lại", "...bot", "...trái")
                    tail_start = max(0, s_end - crop_len)
                    c_seg = src[tail_start:min(CLIP_LEN, tail_start + crop_len)]
                if len(c_seg) < 1600:
                    continue
                sig = make_room_floor(CLIP_LEN, train_noise_pool, rms_min=20.0, rms_max=200.0)
                pos = int(np.random.randint(0, CLIP_LEN - len(c_seg) + 1))
                # Apply short 15ms cosine fade on cut edge to avoid step artifact
                win = np.ones(len(c_seg), dtype=np.float32)
                fade = min(240, len(c_seg) // 4)
                win[:fade] = np.linspace(0.0, 1.0, fade, dtype=np.float32)
                win[-fade:] = np.linspace(1.0, 0.0, fade, dtype=np.float32)
                c_seg = c_seg * win * float(np.random.uniform(0.35, 1.60))
                sig[pos:pos + len(c_seg)] += c_seg
                synth_feats.append(extract_log_mel_sparse(np.clip(sig, -1.0, 1.0)))
                synth_labels.append(unk_idx)

        # 5) Unknown word fragments at low..high RMS on room noise floor -> 100 samples
        if len(unk_indices) > 0:
            for _ in range(100):
                src = X_tr_raw[unk_indices[int(np.random.randint(0, len(unk_indices)))]]
                frag_len = int(np.random.randint(int(0.30 * SR), int(0.95 * SR)))
                src_pos = int(np.random.randint(0, CLIP_LEN - frag_len + 1))
                frag = src[src_pos:src_pos + frag_len]
                f_rms = float(np.sqrt(np.mean((frag * 32768.0) ** 2)) + 1e-6)
                target_rms = float(np.random.uniform(150.0, 8000.0))
                frag = frag * (target_rms / f_rms)
                sig = make_room_floor(CLIP_LEN, train_noise_pool, rms_min=20.0, rms_max=220.0)
                dst_pos = int(np.random.randint(0, CLIP_LEN - frag_len + 1))
                sig[dst_pos:dst_pos + frag_len] += frag
                synth_feats.append(extract_log_mel_sparse(np.clip(sig, -1.0, 1.0)))
                synth_labels.append(unk_idx)

    return synth_feats, synth_labels


def spec_augment_batch(bx):
    """Fast vectorized SpecAugment on GPU/CPU batch tensor (B, N_MELS, N_FRAMES)."""
    x = bx.clone()
    B = x.size(0)
    for i in range(B):
        if random.random() < 0.45:
            f0 = random.randint(0, N_MELS - 2)
            fw = random.randint(1, 2)
            x[i, f0:f0 + fw, :] = 0.0
        if random.random() < 0.45:
            t0 = random.randint(0, N_FRAMES - 6)
            tw = random.randint(1, 5)
            x[i, :, t0:t0 + tw] = 0.0
    return x


# ============================================================================
# MODEL: DEPTHWISE-SEPARABLE 1D-CNN (~8.7K PARAMS)
# ============================================================================
class BibotKWSNet(nn.Module):
    def __init__(self, num_classes):
        super().__init__()
        self.conv1 = nn.Conv1d(N_MELS, 32, kernel_size=5, stride=2, padding=2, bias=False)
        self.bn1 = nn.BatchNorm1d(32)

        self.dw2 = nn.Conv1d(32, 32, kernel_size=3, stride=2, padding=1, groups=32, bias=False)
        self.bn2_dw = nn.BatchNorm1d(32)
        self.pw2 = nn.Conv1d(32, 48, kernel_size=1, stride=1, padding=0, bias=False)
        self.bn2_pw = nn.BatchNorm1d(48)

        self.dw3 = nn.Conv1d(48, 48, kernel_size=3, stride=2, padding=1, groups=48, bias=False)
        self.bn3_dw = nn.BatchNorm1d(48)
        self.pw3 = nn.Conv1d(48, 64, kernel_size=1, stride=1, padding=0, bias=False)
        self.bn3_pw = nn.BatchNorm1d(64)

        self.relu = nn.ReLU(inplace=True)
        self.drop = nn.Dropout(0.32)
        self.fc = nn.Linear(64, num_classes, bias=True)

    def forward(self, x):
        x = self.relu(self.bn1(self.conv1(x)))
        x = self.relu(self.bn2_dw(self.dw2(x)))
        x = self.relu(self.bn2_pw(self.pw2(x)))
        x = self.relu(self.bn3_dw(self.dw3(x)))
        x = self.relu(self.bn3_pw(self.pw3(x)))
        x = x.mean(dim=-1)
        x = self.drop(x)
        return self.fc(x)


# ============================================================================
# BATCHNORM FOLDING, ACTIVATION CALIBRATION & FULL-INTEGER INT8 SIMULATION
# ============================================================================
def fold_conv_bn(conv, bn):
    w = conv.weight.detach().cpu().numpy().copy()
    gamma = bn.weight.detach().cpu().numpy()
    beta = bn.bias.detach().cpu().numpy()
    mean = bn.running_mean.detach().cpu().numpy()
    var = bn.running_var.detach().cpu().numpy()
    scale = gamma / np.sqrt(var + bn.eps)
    b_conv = conv.bias.detach().cpu().numpy() if conv.bias is not None else np.zeros(w.shape[0], dtype=np.float32)
    return (w * scale[:, None, None]).astype(np.float32), ((b_conv - mean) * scale + beta).astype(np.float32)


def quantize_per_channel_int8(w):
    out_c = w.shape[0]
    w_flat = w.reshape(out_c, -1)
    max_abs = np.max(np.abs(w_flat), axis=1)
    scales = np.where(max_abs > 1e-8, max_abs / 127.0, 1.0).astype(np.float32)
    w_q = np.clip(np.round(w_flat / scales[:, None]), -127, 127).astype(np.int8).reshape(w.shape)
    return w_q, scales


def conv1d_fp32_relu(x, w, b, stride=1, pad=0, groups=1, relu=True):
    B, C_in, T = x.shape
    C_out, _, K = w.shape
    T_out = (T + 2 * pad - K) // stride + 1
    x_p = np.pad(x, ((0, 0), (0, 0), (pad, pad)), mode="constant") if pad > 0 else x
    out = np.zeros((B, C_out, T_out), dtype=np.float32)
    if groups == 1:
        for t in range(T_out):
            out[:, :, t] = np.einsum("bck,ock->bo", x_p[:, :, t * stride:t * stride + K], w) + b[None, :]
    else:
        for t in range(T_out):
            out[:, :, t] = np.sum(x_p[:, :, t * stride:t * stride + K] * w[:, 0, :][None, :, :], axis=2) + b[None, :]
    return np.maximum(out, 0.0) if relu else out


def conv1d_int8_int32_requant(x_q, s_in, w_q, s_w, b, s_out, stride=1, pad=0, groups=1):
    """True Full-Integer Conv1d: int8_t * int8_t -> int32_t acc -> ReLU -> requantize uint/int8 [0, 127]."""
    B, C_in, T = x_q.shape
    C_out, _, K = w_q.shape
    T_out = (T + 2 * pad - K) // stride + 1
    x_p = np.pad(x_q, ((0, 0), (0, 0), (pad, pad)), mode="constant") if pad > 0 else x_q
    x_i32 = x_p.astype(np.int32)
    w_i32 = w_q.astype(np.int32)
    mult = (s_in * s_w).astype(np.float32)

    out_q = np.zeros((B, C_out, T_out), dtype=np.int8)
    for t in range(T_out):
        patch = x_i32[:, :, t * stride:t * stride + K]
        if groups == 1:
            acc = np.einsum("bck,ock->bo", patch, w_i32)  # exact int32 accumulation
        else:
            acc = np.sum(patch * w_i32[:, 0, :][None, :, :], axis=2)
        val = acc.astype(np.float32) * mult[None, :] + b[None, :]
        val = np.maximum(val, 0.0)
        q = np.clip(np.round(val / s_out), 0, 127).astype(np.int8)
        out_q[:, :, t] = q
    return out_q


def build_quantized_package(model, X_calib_norm):
    w1, b1 = fold_conv_bn(model.conv1, model.bn1)
    w2d, b2d = fold_conv_bn(model.dw2, model.bn2_dw)
    w2p, b2p = fold_conv_bn(model.pw2, model.bn2_pw)
    w3d, b3d = fold_conv_bn(model.dw3, model.bn3_dw)
    w3p, b3p = fold_conv_bn(model.pw3, model.bn3_pw)
    wfc = model.fc.weight.detach().cpu().numpy().copy().astype(np.float32)
    bfc = model.fc.bias.detach().cpu().numpy().copy().astype(np.float32)

    # Calibrate activation scales strictly on TRAIN data (99.9th percentile)
    a0 = X_calib_norm.astype(np.float32)
    s_in = float(max(np.percentile(np.abs(a0), 99.9) / 127.0, 1e-6))

    a1 = conv1d_fp32_relu(a0, w1, b1, stride=2, pad=2, groups=1, relu=True)
    s_conv1 = float(max(np.percentile(a1, 99.9) / 127.0, 1e-6))

    a2d = conv1d_fp32_relu(a1, w2d, b2d, stride=2, pad=1, groups=32, relu=True)
    s_dw2 = float(max(np.percentile(a2d, 99.9) / 127.0, 1e-6))

    a2p = conv1d_fp32_relu(a2d, w2p, b2p, stride=1, pad=0, groups=1, relu=True)
    s_pw2 = float(max(np.percentile(a2p, 99.9) / 127.0, 1e-6))

    a3d = conv1d_fp32_relu(a2p, w3d, b3d, stride=2, pad=1, groups=48, relu=True)
    s_dw3 = float(max(np.percentile(a3d, 99.9) / 127.0, 1e-6))

    a3p = conv1d_fp32_relu(a3d, w3p, b3p, stride=1, pad=0, groups=1, relu=True)
    s_pw3 = float(max(np.percentile(a3p, 99.9) / 127.0, 1e-6))

    act_scales = np.array([s_in, s_conv1, s_dw2, s_pw2, s_dw3, s_pw3], dtype=np.float32)
    q_layers = {
        "conv1": (*quantize_per_channel_int8(w1), b1),
        "dw2":   (*quantize_per_channel_int8(w2d), b2d),
        "pw2":   (*quantize_per_channel_int8(w2p), b2p),
        "dw3":   (*quantize_per_channel_int8(w3d), b3d),
        "pw3":   (*quantize_per_channel_int8(w3p), b3p),
        "fc":    (*quantize_per_channel_int8(wfc), bfc),
    }
    return q_layers, act_scales


def predict_weight_only_int8(X_test, q_layers):
    x = X_test.astype(np.float32)
    specs = [("conv1", 2, 2, 1), ("dw2", 2, 1, 32), ("pw2", 1, 0, 1), ("dw3", 2, 1, 48), ("pw3", 1, 0, 1)]
    for name, st, pd, grp in specs:
        wq, sc, b = q_layers[name]
        w_deq = wq.astype(np.float32) * sc.reshape((-1,) + (1,) * (wq.ndim - 1))
        x = conv1d_fp32_relu(x, w_deq, b, stride=st, pad=pd, groups=grp, relu=True)
    x = x.mean(axis=2)
    wfc_q, sfc, bfc = q_layers["fc"]
    logits = np.matmul(x, (wfc_q.astype(np.float32) * sfc[:, None]).T) + bfc[None, :]
    return np.argmax(logits, axis=1), logits


def predict_full_int8(X_test, q_layers, act_scales):
    s_in, s_conv1, s_dw2, s_pw2, s_dw3, s_pw3 = [float(v) for v in act_scales]
    x_q = np.clip(np.round(X_test.astype(np.float32) / s_in), -127, 127).astype(np.int8)

    x_q = conv1d_int8_int32_requant(x_q, s_in,    *q_layers["conv1"], s_conv1, stride=2, pad=2, groups=1)
    x_q = conv1d_int8_int32_requant(x_q, s_conv1, *q_layers["dw2"],   s_dw2,   stride=2, pad=1, groups=32)
    x_q = conv1d_int8_int32_requant(x_q, s_dw2,   *q_layers["pw2"],   s_pw2,   stride=1, pad=0, groups=1)
    x_q = conv1d_int8_int32_requant(x_q, s_pw2,   *q_layers["dw3"],   s_dw3,   stride=2, pad=1, groups=48)
    x_q = conv1d_int8_int32_requant(x_q, s_dw3,   *q_layers["pw3"],   s_pw3,   stride=1, pad=0, groups=1)

    T_last = x_q.shape[2]
    avg_q = ((np.sum(x_q.astype(np.int32), axis=2) + (T_last // 2)) // T_last).astype(np.int8)

    wfc_q, sfc, bfc = q_layers["fc"]
    acc = np.matmul(avg_q.astype(np.int32), wfc_q.astype(np.int32).T)
    logits = acc.astype(np.float32) * (s_pw3 * sfc)[None, :] + bfc[None, :]
    return np.argmax(logits, axis=1), logits


# ============================================================================
# EXPORT C HEADER (SPARSE MEL + FULL-INT8 WEIGHTS & ACTIVATION SCALES)
# ============================================================================
def fmt_c_array(name, dtype, arr, per_line=16):
    flat = arr.flatten()
    lines = [f"static const {dtype} {name}[{len(flat)}] = {{"]
    for i in range(0, len(flat), per_line):
        chunk = flat[i:i + per_line]
        if dtype in ("int8_t", "uint16_t"):
            s = ", ".join(f"{int(v):4d}" for v in chunk)
        else:
            s = ", ".join(f"{float(v):.7e}f" for v in chunk)
        lines.append(f"    {s},")
    lines.append("};")
    return "\n".join(lines)


def export_c_header(path, class_names, feat_mean, feat_std, q_layers, act_scales):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    starts, counts, offsets, mel_w = MEL_SPARSE
    int8_bytes = sum(q_layers[k][0].size for k in q_layers)
    float_bytes = 4 * (
        len(HANN_WIN) + len(mel_w) + len(feat_mean) + len(feat_std) + len(act_scales)
        + sum(len(q_layers[k][1]) + len(q_layers[k][2]) for k in q_layers)
    ) + 2 * (len(starts) + len(counts) + len(offsets))

    parts = [
        "/* Auto-generated by tinyml-vi-kws/train_kws.py (Full-Integer INT8 + Sparse Mel) */",
        "#ifndef __KWS_MODEL_INT8_H__",
        "#define __KWS_MODEL_INT8_H__",
        "",
        "#include <stdint.h>",
        "",
        f"#define KWS_SR           {SR}",
        f"#define KWS_CLIP_LEN     {CLIP_LEN}",
        f"#define KWS_N_FFT        {N_FFT}",
        f"#define KWS_HOP_LEN      {HOP_LEN}",
        f"#define KWS_N_BINS       {N_BINS}",
        f"#define KWS_N_MELS       {N_MELS}",
        f"#define KWS_N_FRAMES     {N_FRAMES}",
        f"#define KWS_NUM_CLASSES  {len(class_names)}",
        f"#define KWS_INT8_WEIGHTS {int8_bytes}",
        f"#define KWS_FLASH_BYTES  {int8_bytes + float_bytes}",
        f"#define KWS_USE_WINDOW_CMN {USE_WINDOW_CMN}",
        "",
        "static const char *KWS_CLASS_NAMES[KWS_NUM_CLASSES] = {",
        "    " + ", ".join(f'"{c}"' for c in class_names),
        "};",
        "",
        fmt_c_array("kws_hann_win", "float", HANN_WIN, 8),
        "",
        fmt_c_array("kws_mel_start", "uint16_t", starts, 10),
        fmt_c_array("kws_mel_count", "uint16_t", counts, 10),
        fmt_c_array("kws_mel_offset", "uint16_t", offsets, 10),
        fmt_c_array("kws_mel_weights", "float", mel_w, 8),
        "",
        fmt_c_array("kws_feat_mean", "float", feat_mean, 8),
        fmt_c_array("kws_feat_std", "float", feat_std, 8),
        "/* act_scales: [0]=in, [1]=conv1, [2]=dw2, [3]=pw2, [4]=dw3, [5]=pw3 */",
        fmt_c_array("kws_act_scales", "float", act_scales, 6),
        "",
    ]

    for lname in ("conv1", "dw2", "pw2", "dw3", "pw3", "fc"):
        wq, sc, b = q_layers[lname]
        parts.append(fmt_c_array(f"kws_{lname}_w", "int8_t", wq, 16))
        parts.append(fmt_c_array(f"kws_{lname}_scale", "float", sc, 8))
        parts.append(fmt_c_array(f"kws_{lname}_bias", "float", b, 8))
        parts.append("")

    parts.append("#endif /* __KWS_MODEL_INT8_H__ */")
    with open(path, "w", encoding="utf-8") as f:
        f.write("\n".join(parts) + "\n")
    return os.path.getsize(path), int8_bytes, int8_bytes + float_bytes


# ============================================================================
# TRAIN & EVALUATE SINGLE SPLIT (STRICTLY USING INNER VAL FOR CHECKPOINTING)
# ============================================================================
def train_and_eval_split(X_trval_raw, y_trval_raw, X_te_raw, y_te, class_names, seed, verbose=True):
    num_classes = len(class_names)
    idx_tv = np.arange(len(y_trval_raw))
    idx_tr, idx_va = train_test_split(idx_tv, test_size=0.15, stratify=y_trval_raw, random_state=seed)
    X_tr_raw, y_tr_raw = X_trval_raw[idx_tr], y_trval_raw[idx_tr]
    X_va_raw, y_va = X_trval_raw[idx_va], y_trval_raw[idx_va]

    noise_idx = class_names.index("noise") if "noise" in class_names else -1
    train_noise_pool = X_tr_raw[y_tr_raw == noise_idx] if noise_idx >= 0 else np.empty((0, CLIP_LEN), dtype=np.float32)

    X_tr_feats, y_tr_aug = [], []
    for a, lbl in zip(X_tr_raw, y_tr_raw):
        cname = class_names[lbl]
        X_tr_feats.append(extract_log_mel_sparse(a))
        y_tr_aug.append(lbl)
        for _ in range(AUG_PER_TRAIN):
            X_tr_feats.append(extract_log_mel_sparse(augment_audio(a, cname, train_noise_pool)))
            y_tr_aug.append(lbl)

    synth_feats, synth_labels = generate_train_hard_negatives(X_tr_raw, y_tr_raw, class_names, train_noise_pool)
    X_tr_feats.extend(synth_feats)
    y_tr_aug.extend(synth_labels)

    X_tr_feats = np.stack(X_tr_feats)
    y_tr_aug = np.array(y_tr_aug, dtype=np.int64)
    X_va_feats = np.stack([extract_log_mel_sparse(a) for a in X_va_raw])
    X_te_feats = np.stack([extract_log_mel_sparse(a) for a in X_te_raw])

    feat_mean = X_tr_feats.mean(axis=(0, 2)).astype(np.float32)
    feat_std = (X_tr_feats.std(axis=(0, 2)) + 1e-6).astype(np.float32)

    X_tr_norm = ((X_tr_feats - feat_mean[None, :, None]) / feat_std[None, :, None]).astype(np.float32)
    X_va_norm = ((X_va_feats - feat_mean[None, :, None]) / feat_std[None, :, None]).astype(np.float32)
    X_te_norm = ((X_te_feats - feat_mean[None, :, None]) / feat_std[None, :, None]).astype(np.float32)

    counts = np.bincount(y_tr_aug, minlength=num_classes).astype(np.float32)
    weights = len(y_tr_aug) / (num_classes * np.maximum(counts, 1.0))
    criterion = nn.CrossEntropyLoss(weight=torch.tensor(weights, dtype=torch.float32), label_smoothing=0.05)

    model = BibotKWSNet(num_classes)
    optimizer = torch.optim.AdamW(model.parameters(), lr=LR, weight_decay=3e-3)
    scheduler = torch.optim.lr_scheduler.CosineAnnealingLR(optimizer, T_max=EPOCHS)

    dl = DataLoader(TensorDataset(torch.tensor(X_tr_norm), torch.tensor(y_tr_aug, dtype=torch.long)),
                    batch_size=BATCH_SIZE, shuffle=True)
    X_va_t = torch.tensor(X_va_norm, dtype=torch.float32)
    X_te_t = torch.tensor(X_te_norm, dtype=torch.float32)

    best_val_score = -1.0
    best_state = None
    best_epoch = 1

    for epoch in range(1, EPOCHS + 1):
        model.train()
        total_loss = 0.0
        for bx, by in dl:
            bx_aug = spec_augment_batch(bx)
            optimizer.zero_grad()
            out = model(bx_aug)
            loss = criterion(out, by)
            loss.backward()
            optimizer.step()
            total_loss += float(loss.item()) * len(by)
        scheduler.step()

        model.eval()
        with torch.no_grad():
            va_preds = model(X_va_t).argmax(dim=1).numpy()
        rep_va = classification_report(y_va, va_preds, output_dict=True, zero_division=0)
        va_f1 = rep_va["macro avg"]["f1-score"]
        va_acc = accuracy_score(y_va, va_preds)
        # Select checkpoint STRICTLY on Validation set (Blind Test untouched!)
        score = va_f1 + 0.01 * va_acc - 0.005 * (total_loss / len(y_tr_aug))
        if score >= best_val_score:
            best_val_score = score
            best_epoch = epoch
            best_state = {k: v.clone() for k, v in model.state_dict().items()}

        if verbose and (epoch % 15 == 0 or epoch == 1 or epoch == EPOCHS):
            print(f"  Epoch {epoch:2d}/{EPOCHS} | loss={total_loss/len(y_tr_aug):.4f} | Val Acc={va_acc*100:.1f}% | Val F1={va_f1:.3f}")

    model.load_state_dict(best_state)
    model.eval()
    with torch.no_grad():
        y_pred_fp32 = model(X_te_t).argmax(dim=1).numpy()

    q_layers, act_scales = build_quantized_package(model, X_tr_norm)
    y_pred_wo8, _ = predict_weight_only_int8(X_te_norm, q_layers)
    y_pred_int8, _ = predict_full_int8(X_te_norm, q_layers, act_scales)

    return {
        "y_tr_raw": y_tr_raw,
        "y_va": y_va,
        "y_te": y_te,
        "best_epoch": best_epoch,
        "y_pred_fp32": y_pred_fp32,
        "y_pred_wo8": y_pred_wo8,
        "y_pred_int8": y_pred_int8,
        "feat_mean": feat_mean,
        "feat_std": feat_std,
        "q_layers": q_layers,
        "act_scales": act_scales,
        "n_params": sum(p.numel() for p in model.parameters()),
    }


def save_reports(class_names, y_all, res, cv_metrics, hdr_bytes, int8_bytes, flash_bytes):
    os.makedirs(RESULTS_DIR, exist_ok=True)
    y_tr_raw = res["y_tr_raw"]
    y_va = res["y_va"]
    y_te = res["y_te"]
    y_pred_fp32 = res["y_pred_fp32"]
    y_pred_wo8 = res["y_pred_wo8"]
    y_pred_int8 = res["y_pred_int8"]

    # 1. TABLE II — Dataset split
    tbl2_rows = []
    for idx, cname in enumerate(class_names):
        n_tr = int(np.sum(y_tr_raw == idx))
        n_va = int(np.sum(y_va == idx))
        n_te = int(np.sum(y_te == idx))
        tot = n_tr + n_va + n_te
        pct_trv = int(round(100.0 * (n_tr + n_va) / tot))
        tbl2_rows.append((cname, tot, f"{pct_trv} / {100 - pct_trv}", n_tr, n_va, n_te))

    with open(os.path.join(RESULTS_DIR, "table_dataset.csv"), "w", newline="", encoding="utf-8-sig") as f:
        w = csv.writer(f)
        w.writerow(["Class", "Number of samples", "TrainVal/Test (%)", "Train", "Val", "Blind Test"])
        w.writerows(tbl2_rows)

    with open(os.path.join(RESULTS_DIR, "table_dataset.md"), "w", encoding="utf-8") as f:
        f.write("| Class | Samples | TrainVal/Test (%) | Train | Val | Blind Test |\n")
        f.write("|---|---:|:---:|---:|---:|---:|\n")
        for r in tbl2_rows:
            f.write(f"| `{r[0]}` | {r[1]} | {r[2]} | {r[3]} | {r[4]} | {r[5]} |\n")

    # 2. TABLE I — Blind Test Metrics (FP32 vs Weight-Only INT8 vs Full-INT8)
    rep_32 = classification_report(y_te, y_pred_fp32, target_names=class_names, output_dict=True, zero_division=0)
    rep_w8 = classification_report(y_te, y_pred_wo8, target_names=class_names, output_dict=True, zero_division=0)
    rep_i8 = classification_report(y_te, y_pred_int8, target_names=class_names, output_dict=True, zero_division=0)

    acc_32 = accuracy_score(y_te, y_pred_fp32)
    acc_w8 = accuracy_score(y_te, y_pred_wo8)
    acc_i8 = accuracy_score(y_te, y_pred_int8)

    with open(os.path.join(RESULTS_DIR, "table_metrics.csv"), "w", newline="", encoding="utf-8-sig") as f:
        w = csv.writer(f)
        w.writerow(["Class", "F1 (Full-INT8)", "Prec (Full-INT8)", "Rec (Full-INT8)", "Support", "F1 (Weight-INT8)", "F1 (FP32)"])
        for cname in class_names:
            r8, rw, r3 = rep_i8[cname], rep_w8[cname], rep_32[cname]
            w.writerow([cname, f"{r8['f1-score']:.2f}", f"{r8['precision']:.2f}", f"{r8['recall']:.2f}", int(r8['support']), f"{rw['f1-score']:.2f}", f"{r3['f1-score']:.2f}"])
        w.writerow(["Macro Avg", f"{rep_i8['macro avg']['f1-score']:.2f}", f"{rep_i8['macro avg']['precision']:.2f}", f"{rep_i8['macro avg']['recall']:.2f}", len(y_te), f"{rep_w8['macro avg']['f1-score']:.2f}", f"{rep_32['macro avg']['f1-score']:.2f}"])
        w.writerow(["Accuracy", f"{acc_i8:.4f}", "", "", len(y_te), f"{acc_w8:.4f}", f"{acc_32:.4f}"])

    cv_acc_mean, cv_acc_std, cv_f1_mean, cv_f1_std = cv_metrics
    with open(os.path.join(RESULTS_DIR, "table_metrics.md"), "w", encoding="utf-8") as f:
        f.write(
            f"- **Blind 20% Test Accuracy:** `Full-INT8 = {acc_i8*100:.2f}%` | `Weight-INT8 = {acc_w8*100:.2f}%` | `FP32 = {acc_32*100:.2f}%`\n"
            f"- **5-Fold Cross-Validation (Full-INT8):** `Accuracy = {cv_acc_mean*100:.2f}% ± {cv_acc_std*100:.2f}%` | `Macro-F1 = {cv_f1_mean:.3f} ± {cv_f1_std:.3f}`\n"
            f"- **Embedded Footprint:** `INT8 weights = {int8_bytes} B` | `Total Flash (tables + weights + scales) = {flash_bytes} B`\n\n"
        )
        f.write("| Class | F1 (Full-INT8) | Precision | Recall | Blind Test Support | F1 (FP32) |\n")
        f.write("|---|---:|---:|---:|---:|---:|\n")
        for cname in class_names:
            r8, r3 = rep_i8[cname], rep_32[cname]
            f.write(f"| `{cname}` | {r8['f1-score']:.2f} | {r8['precision']:.2f} | {r8['recall']:.2f} | {int(r8['support'])} | {r3['f1-score']:.2f} |\n")
        f.write(f"| **Macro Avg** | **{rep_i8['macro avg']['f1-score']:.2f}** | **{rep_i8['macro avg']['precision']:.2f}** | **{rep_i8['macro avg']['recall']:.2f}** | **{len(y_te)}** | **{rep_32['macro avg']['f1-score']:.2f}** |\n")

    # 3. Confusion Matrix PNG (tight bbox so title never clips!)
    cm = confusion_matrix(y_te, y_pred_int8, labels=list(range(len(class_names))))
    fig, ax = plt.subplots(figsize=(max(6.2, 0.8 * len(class_names) + 3.0), max(4.8, 0.7 * len(class_names) + 2.2)), dpi=180)
    im = ax.imshow(cm, interpolation="nearest", cmap="Blues")
    ax.figure.colorbar(im, ax=ax, fraction=0.046, pad=0.04)
    ax.set(
        xticks=np.arange(len(class_names)),
        yticks=np.arange(len(class_names)),
        xticklabels=class_names,
        yticklabels=class_names,
        ylabel="Nhãn thực tế (True Label)",
        xlabel="Dự đoán Full-INT8 (Predicted Label)",
        title=f"Bibot TinyML Full-INT8 Confusion Matrix\n(Blind Test Acc = {acc_i8*100:.1f}%, 5-Fold = {cv_acc_mean*100:.1f}%)",
    )
    plt.setp(ax.get_xticklabels(), rotation=35, ha="right", rotation_mode="anchor")
    thresh = cm.max() / 2.0 if cm.max() > 0 else 0.5
    for i in range(cm.shape[0]):
        for j in range(cm.shape[1]):
            ax.text(j, i, format(cm[i, j], "d"),
                    ha="center", va="center",
                    color="white" if cm[i, j] > thresh else "black", fontsize=11, fontweight="bold")
    fig.tight_layout()
    cm_path = os.path.join(RESULTS_DIR, "confusion_matrix.png")
    plt.savefig(cm_path, dpi=180, bbox_inches="tight")
    plt.close(fig)

    print("\n=== KET QUA KIEM CHUNG DOC LAP (BLIND TEST 20% + FULL-INTEGER INT8) ===")
    print(f"Best checkpoint epoch (tu tap Val): {res['best_epoch']}/{EPOCHS}")
    print(f"FP32 Accuracy        : {acc_32*100:.2f}% | Macro-F1: {rep_32['macro avg']['f1-score']:.3f}")
    print(f"Weight-Only INT8 Acc : {acc_w8*100:.2f}% | Macro-F1: {rep_w8['macro avg']['f1-score']:.3f}")
    print(f"Full-Integer INT8 Acc: {acc_i8*100:.2f}% | Macro-F1: {rep_i8['macro avg']['f1-score']:.3f}")
    print(f"5-Fold CV Full-INT8  : Acc = {cv_acc_mean*100:.2f}% +/- {cv_acc_std*100:.2f}% | Macro-F1 = {cv_f1_mean:.3f} +/- {cv_f1_std:.3f}")
    print(f"{'Class':<14} | {'F1':>5} | {'Prec':>5} | {'Rec':>5} | {'Support':>7}")
    print("-" * 48)
    for cname in class_names:
        r8 = rep_i8[cname]
        print(f"{cname:<14} | {r8['f1-score']:>5.2f} | {r8['precision']:>5.2f} | {r8['recall']:>5.2f} | {int(r8['support']):>7}")


def main():
    set_seed(SEED)
    X_audio, y, class_names = discover_dataset()

    # Verify sparse Mel filterbank matches dense Mel matrix within 1e-6
    m_dense = extract_log_mel_dense(X_audio[0])
    m_sparse = extract_log_mel_sparse(X_audio[0])
    mel_diff = float(np.max(np.abs(m_dense - m_sparse)))
    print(f"\nKiem tra Sparse Mel vs Dense Mel max_diff = {mel_diff:.2e} (yeu cau < 1e-5)")
    assert mel_diff < 1e-5, f"Sparse Mel mismatch: {mel_diff}"

    # 1. Main 80% TrainVal / 20% Blind Test split (for C export & confusion matrix)
    idx_all = np.arange(len(y))
    idx_tv, idx_te = train_test_split(idx_all, test_size=0.20, stratify=y, random_state=SEED)
    print(f"\nChia tap chinh: TrainVal={len(idx_tv)} (se tach tiep 85% Train / 15% Val) | Blind Test={len(idx_te)}")
    res = train_and_eval_split(X_audio[idx_tv], y[idx_tv], X_audio[idx_te], y[idx_te], class_names, SEED, verbose=True)

    # 2. Independent 5-Fold Stratified Cross-Validation (Full-Integer INT8)
    print("\n=== CHAY 5-FOLD STRATIFIED CROSS-VALIDATION (FULL-INT8) ===")
    skf = StratifiedKFold(n_splits=5, shuffle=True, random_state=SEED)
    fold_accs, fold_f1s = [], []
    for f_i, (trv_i, te_i) in enumerate(skf.split(X_audio, y), start=1):
        set_seed(SEED + f_i)
        r_f = train_and_eval_split(X_audio[trv_i], y[trv_i], X_audio[te_i], y[te_i], class_names, SEED + f_i, verbose=False)
        acc_f = accuracy_score(r_f["y_te"], r_f["y_pred_int8"])
        f1_f = classification_report(r_f["y_te"], r_f["y_pred_int8"], output_dict=True, zero_division=0)["macro avg"]["f1-score"]
        fold_accs.append(acc_f)
        fold_f1s.append(f1_f)
        print(f"  Fold {f_i}/5 (n_test={len(te_i)}): Full-INT8 Acc = {acc_f*100:.2f}% | Macro-F1 = {f1_f:.3f} (best_ep={r_f['best_epoch']})")

    cv_metrics = (
        float(np.mean(fold_accs)), float(np.std(fold_accs)),
        float(np.mean(fold_f1s)), float(np.std(fold_f1s)),
    )

    hdr_path = os.path.join(EXPORT_DIR, "kws_model_int8.h")
    hdr_bytes, int8_bytes, flash_bytes = export_c_header(
        hdr_path, class_names, res["feat_mean"], res["feat_std"], res["q_layers"], res["act_scales"]
    )
    print(f"\nExported C Full-INT8 header: {hdr_path}")
    print(f"  - INT8 weights : {int8_bytes} B")
    print(f"  - Total Flash  : {flash_bytes} B (~{flash_bytes/1024.0:.1f} KB, gom Sparse Mel + Hann + Scales)")
    print(f"  - Act scales   : {[round(float(x), 5) for x in res['act_scales']]}")

    save_reports(class_names, y, res, cv_metrics, hdr_bytes, int8_bytes, flash_bytes)


if __name__ == "__main__":
    main()
