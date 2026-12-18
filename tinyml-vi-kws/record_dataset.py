# -*- coding: utf-8 -*-
"""
Wireless Dataset Recorder for Bibot Vietnamese TinyML KWS (11 Classes).
Captures raw 16kHz 16-bit mono WAV clips directly from ESP32-S3's INMP441 microphone
over Wi-Fi via GET http://<ESP32_IP>/capture?ms=1200 (zero USB cable needed!).
"""

import argparse
import csv
import io
import os
import sys
import time
import urllib.request
import wave
import array
import math
try:
    import numpy as np
except ImportError:
    np = None


CLASSES = [
    # (folder_name, Vietnamese spoken prompt, target_count)
    ("noise",     "Im lặng / Tiếng ồn nền / Tiếng quạt / Tiếng động cơ", 80),
    ("unknown",   "Từ nói ngẫu nhiên khác lệnh (ví dụ: alo, xin chào, một hai ba, hôm nay...)", 80),
    ("hey_bibot", "Hey Bibot", 35),
    ("tien_len",  "Tiến lên", 35),
    ("lui_lai",   "Lùi lại", 35),
    ("re_trai",   "Rẽ trái", 35),
    ("re_phai",   "Rẽ phải", 35),
    ("dung_lai",  "Dừng lại", 35),
    ("lac_dau",   "Lắc đầu", 35),
    ("nhin_trai", "Nhìn trái", 35),
    ("nhin_phai", "Nhìn phải", 35),
]

DATASET_DIR = os.path.join(os.path.dirname(os.path.abspath(__file__)), "dataset")


def ensure_dirs():
    os.makedirs(DATASET_DIR, exist_ok=True)
    for label, _, _ in CLASSES:
        os.makedirs(os.path.join(DATASET_DIR, label), exist_ok=True)


def list_wavs(label):
    d = os.path.join(DATASET_DIR, label)
    if not os.path.isdir(d):
        return []
    return sorted([f for f in os.listdir(d) if f.lower().endswith(".wav")])


def show_status_and_export_csv():
    ensure_dirs()
    total = 0
    noise_unk = 0
    rows = []
    print("\n=== THONG KE BO DU LIEU TINYML TIENG VIET BIBOT (11 LOP) ===")
    print(f"{'Lop (Nhan)':<14} | {'Hien co':>7} | {'Muc tieu':>8} | {'Khau lenh doc'}")
    print("-" * 82)
    for label, prompt, target in CLASSES:
        cnt = len(list_wavs(label))
        total += cnt
        if label in ("noise", "unknown"):
            noise_unk += cnt
        rows.append((label, cnt, target, prompt))
        print(f"{label:<14} | {cnt:>7} | {target:>8} | {prompt}")
    print("-" * 82)
    ratio = (100.0 * noise_unk / total) if total > 0 else 0.0
    print(f"TONG MAU: {total} / 475 | Nhom chan nhieu (noise+unknown): {noise_unk} ({ratio:.1f}% - muc tieu ~33.7%)")

    csv_path = os.path.join(DATASET_DIR, "dataset_summary.csv")
    with open(csv_path, "w", newline="", encoding="utf-8-sig") as f:
        w = csv.writer(f)
        w.writerow(["label", "current_count", "target_count", "prompt"])
        for r in rows:
            w.writerow(r)
    print(f"Da xuat bang thong ke: {csv_path}\n")


def fetch_wav(host, ms):
    url = f"http://{host}/capture?ms={ms}"
    req = urllib.request.Request(url, method="GET")
    with urllib.request.urlopen(req, timeout=(ms / 1000.0) + 4.0) as resp:
        data = resp.read()
    with wave.open(io.BytesIO(data), "rb") as wf:
        assert wf.getnchannels() == 1
        assert wf.getsampwidth() == 2
        assert wf.getframerate() == 16000
        raw_frames = wf.readframes(wf.getnframes())
    if np is not None:
        pcm = np.frombuffer(raw_frames, dtype=np.int16)
        rms = float(np.sqrt(np.mean(pcm.astype(np.float64) ** 2))) if len(pcm) else 0.0
        peak_pct = (100.0 * float(np.max(np.abs(pcm))) / 32767.0) if len(pcm) else 0.0
        n_samples = len(pcm)
    else:
        pcm = array.array("h")
        pcm.frombytes(raw_frames)
        n_samples = len(pcm)
        rms = math.sqrt(sum(v * v for v in pcm) / n_samples) if n_samples else 0.0
        peak_pct = (100.0 * max(abs(v) for v in pcm) / 32767.0) if n_samples else 0.0
    return data, rms, peak_pct, n_samples


def next_filename(label):
    d = os.path.join(DATASET_DIR, label)
    existing = list_wavs(label)
    idx = len(existing) + 1
    while True:
        name = f"{label}_{idx:04d}.wav"
        p = os.path.join(d, name)
        if not os.path.exists(p):
            return p, name
        idx += 1


def record_label(label, count, host, ms, auto_mode):
    valid_labels = {c[0]: (c[1], c[2]) for c in CLASSES}
    if label not in valid_labels:
        print(f"Nhan khong hop le: '{label}'. Cac nhan hop le: {', '.join(valid_labels.keys())}")
        sys.exit(1)

    ensure_dirs()
    prompt, default_target = valid_labels[label]
    if count is None:
        count = default_target

    existing_cnt = len(list_wavs(label))
    print(f"\n=== THU AM NHAN: '{label}' ===")
    print(f"Khau lenh doc : {prompt}")
    print(f"Hien da co    : {existing_cnt} mau | Se thu them: {count} mau ({ms} ms/mau @ 16kHz)")
    print(f"Nguon mic     : http://{host}/capture?ms={ms}")
    if auto_mode:
        print("Che do TU DONG (--auto): se lien tuc thu tung doan 1.2s (Nhan Ctrl+C de dung).\n")
    else:
        print("Cach dung: Nhan [Enter] -> Cho '>>> NOI NGAY!' -> Doc ro -> Nhan [Enter] luu (hoac 'r' bo qua thu lai, 'q' thoat).\n")

    saved = 0
    while saved < count:
        if auto_mode:
            print(f"[{saved + 1}/{count}] Dang thu '{label}'...", end=" ", flush=True)
            time.sleep(0.2)
        else:
            cmd = input(f"[{saved + 1}/{count}] Nhan Enter de thu '{label}' (hoac q de thoat): ").strip().lower()
            if cmd == "q":
                break
            print(f"  >>> NOI NGAY: '{prompt}' ...", end=" ", flush=True)

        try:
            wav_bytes, rms, peak_pct, n_samples = fetch_wav(host, ms)
        except Exception as e:
            print(f"\n  [LOI KET NOI] {e}")
            if auto_mode:
                time.sleep(1.0)
                continue
            else:
                continue

        warn = ""
        if label != "noise" and rms < 35:
            warn = "  [CANH BAO: qua nho (RMS < 35)!]"
        elif peak_pct >= 99.0:
            warn = "  [CANH BAO: bi re/clip (Peak >= 99%)!]"

        print(f"Xong ({n_samples} mau, RMS={rms:.1f}, Peak={peak_pct:.1f}%){warn}")

        if not auto_mode:
            act = input("  Enter = LUU | r = Thu lai (bo) | q = Thoat: ").strip().lower()
            if act == "q":
                break
            if act == "r":
                print("  -> Da bo mau nay, thu lai!")
                continue

        out_path, fname = next_filename(label)
        with open(out_path, "wb") as f:
            f.write(wav_bytes)
        saved += 1
        print(f"  -> Da luu: {label}/{fname}")

    show_status_and_export_csv()


def main():
    parser = argparse.ArgumentParser(description="Bibot Wireless Dataset Recorder (11 classes)")
    parser.add_argument("label", nargs="?", help="Ten lop (vd: hey_bibot, tien_len, noise, unknown...)")
    parser.add_argument("count", nargs="?", type=int, default=None, help="So mau muon thu them")
    parser.add_argument("--host", default="192.168.10.1", help="IP cua ESP32-S3 (mac dinh 192.168.10.1)")
    parser.add_argument("--ms", type=int, default=1200, help="Do dai moi mau ms (500..3000, mac dinh 1200)")
    parser.add_argument("--auto", action="store_true", help="Tu dong thu lien tuc (rat tien cho lop 'noise')")
    parser.add_argument("--status", action="store_true", help="Chi hien thi bang thong ke & xuat CSV")
    args = parser.parse_args()

    if args.status or not args.label:
        show_status_and_export_csv()
        return

    record_label(args.label, args.count, args.host, args.ms, args.auto)


if __name__ == "__main__":
    main()
