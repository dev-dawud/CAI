# CAI v0.1 — Reproducible BPE Token Benchmark Results

- **Tokenizer Library:** `tiktoken` `0.14.0` (`o200k_base` & `cl100k_base`)
- **Corpus Size:** `10` semantically equivalent tasks across **4 variants** (`40` executable files)
- **Semantic Verification:** `PASSED (40/40 compiled & executed)`
- **Mean `cai check --ai-json` Latency:** `0.158 ms` per file

---

## 1. Aggregate Token Summary (10-Task Corpus)

| Scope & Tokenizer | CAI (`.cai`) | C++20 (`.cpp`) | Typed Python | Untyped Python | CAI vs. C++20 | CAI vs. Typed Py | CAI vs. Untyped Py |
| :--- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| **Full Module (Code + Tests)** `o200k_base` | **822** | 1406 | 853 | 773 | **-41.5%** | **-3.6%** | +6.3% |
| **Functions & Contracts Only** `o200k_base` | **430** | 860 | 468 | 388 | **-50.0%** | **-8.1%** | +10.8% |
| **Full Module (Code + Tests)** `cl100k_base` | **818** | 1394 | 849 | 769 | **-41.3%** | **-3.6%** | +6.4% |
| **Functions & Contracts Only** `cl100k_base` | **429** | 848 | 467 | 387 | **-49.4%** | **-8.1%** | +10.8% |

---

## 2. Per-Task Breakdown (`o200k_base` — GPT-4o / o1 / o3 / GPT-4.1)

| Task | CAI (Full / Logic) | C++20 (Full / Logic) | Typed Py (Full / Logic) | Untyped Py (Full / Logic) | CAI vs. C++20 (Full) | CAI vs. Typed Py (Full) |
| :--- | ---: | ---: | ---: | ---: | ---: | ---: |
| `01_sum_pos_double` | **70** / 31 | 130 / 77 | 75 / 37 | 69 / 31 | **-46.2%** | **-6.7%** |
| `02_even_squares_sum` | **76** / 43 | 129 / 80 | 77 / 45 | 72 / 40 | **-41.1%** | **-1.3%** |
| `03_factorial` | **70** / 33 | 101 / 45 | 71 / 34 | 66 / 29 | **-30.7%** | **-1.4%** |
| `04_clamp_and_count` | **92** / 48 | 154 / 96 | 97 / 54 | 87 / 44 | **-40.3%** | **-5.2%** |
| `05_count_in_window` | **97** / 46 | 164 / 99 | 103 / 53 | 91 / 41 | **-40.9%** | **-5.8%** |
| `06_max_abs_delta` | **88** / 53 | 169 / 120 | 94 / 60 | 81 / 47 | **-47.9%** | **-6.4%** |
| `07_all_bounded_positive` | **91** / 36 | 169 / 92 | 99 / 44 | 91 / 36 | **-46.2%** | **-8.1%** |
| `08_collatz_steps` | **90** / 61 | 123 / 80 | 92 / 63 | 87 / 58 | **-26.8%** | **-2.2%** |
| `09_dot_product` | **73** / 41 | 138 / 92 | 72 / 41 | 63 / 32 | **-47.1%** | +1.4% |
| `10_count_char` | **75** / 38 | 129 / 79 | 73 / 37 | 66 / 30 | **-41.9%** | +2.7% |

---

## 3. Zero-Shot System-Prompt Break-Even Analysis

Because existing LLMs were not pre-trained on `.cai`, zero-shot generation requires including the compact grammar block from `SPEC.md` Section 1 in the system prompt:

- **System-Prompt Cheatsheet Cost:** `184` tokens (`o200k_base`) / `184` tokens (`cl100k_base`)
- **Uncached Break-Even vs. C++20:** **`4` functions/tasks** (net token win for every task beyond `4`, or immediately on task 1 with provider prompt caching)
- **Uncached Break-Even vs. Typed Python:** **`60` functions/tasks**

## 4. Reproduce Locally

```powershell
cmake -S . -B build
cmake --build build --config Release
benchmarks\.venv\Scripts\python.exe benchmarks\run_token_benchmark.py
```
