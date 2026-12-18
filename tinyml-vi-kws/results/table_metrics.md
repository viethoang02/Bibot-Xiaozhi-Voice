- **Blind 20% Test Accuracy:** `Full-INT8 = 92.11%` | `Weight-INT8 = 92.11%` | `FP32 = 92.11%`
- **5-Fold Cross-Validation (Full-INT8):** `Accuracy = 92.83% ± 1.82%` | `Macro-F1 = 0.942 ± 0.013`
- **Embedded Footprint:** `INT8 weights = 8560 B` | `Total Flash (tables + weights + scales) = 14492 B`

| Class | F1 (Full-INT8) | Precision | Recall | Blind Test Support | F1 (FP32) |
|---|---:|---:|---:|---:|---:|
| `noise` | 0.86 | 1.00 | 0.75 | 16 | 0.86 |
| `unknown` | 0.89 | 0.85 | 0.94 | 18 | 0.89 |
| `hey_bibot` | 0.93 | 0.88 | 1.00 | 7 | 0.93 |
| `tien_len` | 0.88 | 0.78 | 1.00 | 7 | 0.88 |
| `lui_lai` | 1.00 | 1.00 | 1.00 | 7 | 1.00 |
| `re_trai` | 1.00 | 1.00 | 1.00 | 7 | 1.00 |
| `re_phai` | 1.00 | 1.00 | 1.00 | 7 | 1.00 |
| `dung_lai` | 0.92 | 1.00 | 0.86 | 7 | 0.92 |
| **Macro Avg** | **0.94** | **0.94** | **0.94** | **76** | **0.94** |
