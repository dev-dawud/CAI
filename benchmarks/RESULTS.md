# CAI v0.3 — Reproducible BPE Token Benchmark Results (with v0.1 $\rightarrow$ v0.3 Delta)

- **Tokenizer Library:** `tiktoken` `0.14.0` (`o200k_base` & `cl100k_base`)
- **Corpus Size:** `10` semantically equivalent tasks across **4 variants** (`40` executable files; `.cpp`, `.typed.py`, and `.untyped.py` untouched from v0.1)
- **Semantic Verification:** `PASSED (40/40 compiled & executed)`
- **Mean `cai check --ai-json` Latency:** `0.083 ms` per file

---

## 1. Aggregate Token Summary & v0.1 $\rightarrow$ v0.3 Delta (10-Task Corpus)

| Scope & Tokenizer | CAI v0.1 | **CAI v0.3** | v0.3 vs. v0.1 | C++20 | Typed Py | Untyped Py | v0.3 vs. C++20 | v0.3 vs. Typed Py | v0.3 vs. Untyped Py |
| :--- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| **Full Module (Code + Tests)** `o200k_base` | 822 | **755** | **-67** (**-8.2%**) | 1406 | 853 | 773 | **-46.3%** | **-11.5%** | **-2.3%** |
| **Functions & Contracts Only** `o200k_base` | 430 | **418** | **-12** (**-2.8%**) | 860 | 468 | 388 | **-51.4%** | **-10.7%** | +7.7% |
| **Full Module (Code + Tests)** `cl100k_base` | 818 | **753** | **-65** (**-8.0%**) | 1394 | 849 | 769 | **-46.0%** | **-11.3%** | **-2.1%** |
| **Functions & Contracts Only** `cl100k_base` | 429 | **417** | **-12** (**-2.8%**) | 848 | 467 | 387 | **-50.8%** | **-10.7%** | +7.8% |

---

## 2. Per-Task Breakdown (`o200k_base` — GPT-4o / o1 / o3 / GPT-4.1)

| Task | CAI v0.1 (Full / Logic) | **CAI v0.3 (Full / Logic)** | v0.3 $\Delta$ (Full) | C++20 | Typed Py | Untyped Py | v0.3 vs. C++20 | v0.3 vs. Typed Py |
| :--- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| `01_sum_pos_double` | 70 / 31 | **65** / 31 | **-5** | 130 / 77 | 75 / 37 | 69 / 31 | **-50.0%** | **-13.3%** |
| `02_even_squares_sum` | 76 / 43 | **64** / 41 | **-12** | 129 / 80 | 77 / 45 | 72 / 40 | **-50.4%** | **-16.9%** |
| `03_factorial` | 70 / 33 | **61** / 33 | **-9** | 101 / 45 | 71 / 34 | 66 / 29 | **-39.6%** | **-14.1%** |
| `04_clamp_and_count` | 92 / 48 | **87** / 48 | **-5** | 154 / 96 | 97 / 54 | 87 / 44 | **-43.5%** | **-10.3%** |
| `05_count_in_window` | 97 / 46 | **93** / 46 | **-4** | 164 / 99 | 103 / 53 | 91 / 41 | **-43.3%** | **-9.7%** |
| `06_max_abs_delta` | 88 / 53 | **84** / 53 | **-4** | 169 / 120 | 94 / 60 | 81 / 47 | **-50.3%** | **-10.6%** |
| `07_all_bounded_positive` | 91 / 36 | **87** / 36 | **-4** | 169 / 92 | 99 / 44 | 91 / 36 | **-48.5%** | **-12.1%** |
| `08_collatz_steps` | 90 / 61 | **82** / 61 | **-8** | 123 / 80 | 92 / 63 | 87 / 58 | **-33.3%** | **-10.9%** |
| `09_dot_product` | 73 / 41 | **71** / 40 | **-2** | 138 / 92 | 72 / 41 | 63 / 32 | **-48.6%** | **-1.4%** |
| `10_count_char` | 75 / 38 | **61** / 29 | **-14** | 129 / 79 | 73 / 37 | 66 / 30 | **-52.7%** | **-16.4%** |

---

## 3. Zero-Shot System-Prompt Break-Even Analysis (v0.1 vs. v0.3)

Embedding the complete CAI v0.3 grammar cheatsheet from `SPEC.md` Section 1 (with zero meta-`|` separators):

- **System-Prompt Cheatsheet Cost:** **`295` tokens** (`o200k_base`; `294` in `cl100k_base`; vs. `184` tokens in v0.1)
- **Uncached Break-Even vs. C++20:** **`5` functions/tasks** (`4.53` exact across v0.3's richer feature set including `fold`, bounds-checked indexing, and `ens`; immediate win on task 1 with prompt caching)
- **Uncached Break-Even vs. Typed Python:** **`31` functions/tasks** (~2× faster break-even than `60` in v0.1!)
- **Uncached Break-Even vs. Untyped Python:** **`164` functions/tasks** (in v0.1, untyped Python was shorter; in v0.3, statically typed CAI is **-2.3%** more compact than untyped Python across full self-tested modules)

## 4. Reproduce Locally

```powershell
cmake -S . -B build
cmake --build build --config Release
benchmarks\.venv\Scripts\python.exe benchmarks\run_token_benchmark.py
```
