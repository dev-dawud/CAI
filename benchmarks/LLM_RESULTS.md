# CAI v0.2 vs. C++20 — LLM Zero-Shot & Repair-Loop Benchmark (huihui-qwen3.5-9b-abliterated)

- **Timestamp (UTC):** `2026-12-17T21:03:53Z`
- **Model:** `huihui-qwen3.5-9b-abliterated` (`http://localhost:1235/v1`)
- **Temperature / Max Attempts:** `0.0` / `k = 3` (`exec_timeout = 5.0s`)
- **C++20 Compiler Driver:** `msvc:cl.exe` (isolated `/c /diagnostics:caret` + shared C++20 hidden tests)
- **Tokenizer Accounting:** API `usage` with `tiktoken` (`o200k_base`) breakdown

---

## 1. Accuracy & Repair Efficiency (10 Unseen Tasks)

| Metric | **CAI v0.2** | **C++20** | Delta / Note |
| :--- | ---: | ---: | :--- |
| **`Pass@1` (Zero-Shot)** | **1/10 (10.0%)** | 7/10 (70.0%) | `-6` tasks |
| **`Pass@3` (With Compiler Repair)** | **1/10 (10.0%)** | 7/10 (70.0%) | `-6` tasks |
| **Mean Attempts (Solved Tasks)** | **1.00** | 1.00 | Lower means fewer repair loops |
| **System-Prompt Cost (1x)** | `254` | `84` | Includes full CAI v0.2 cheatsheet |
| **Mean Error-Feedback Tokens / Failed Turn** | **389.6** | 52.3 | +644.9% larger diagnostics |

---

## 2. Three-Way Tokens-to-Green Accounting

| Aggregation Scope | Metric | **CAI v0.2** | **C++20** | CAI vs. C++20 |
| :--- | :--- | ---: | ---: | ---: |
| **A. All 10 Tasks Total** *(incl. failed retries)* | **Generated Output Tokens** | **5040** *(code: 4874)* | 6334 *(code: 5784)* | **-20.4%** |
| **A. All 10 Tasks Total** | Error-Feedback Tokens Sent | **6941** | 315 | +2103.5% |
| **A. All 10 Tasks Total** | **Total Tokens (Session Prompt-Cached)** | **13425** | 8151 | +64.7% |
| **A. All 10 Tasks Total** | Total Tokens (Per-Task Cached) | **15711** | 8907 | +76.4% |
| **A. All 10 Tasks Total** | Total Tokens (Uncached Raw API Sum) | **32403** | 16900 | +91.7% |
| **B. Mean per Solved Task** *(CAI n=1, C++ n=7)* | Mean Output Tokens-to-Green | **63.0** | 171.6 | **-63.3%** |
| **B. Mean per Solved Task** | Mean Total (Per-Task Cached) | **462.0** | 376.6 | +22.7% |
| **B. Mean per Solved Task** | Mean Total (Uncached Raw API) | **491.0** | 403.0 | +21.8% |
| **C. Matched Intersection** *(Both Solved: n=0)* | **Matched Output Tokens** | **N/A** | N/A | N/A |
| **C. Matched Intersection** *(n=0)* | **Matched Total (Session Prompt-Cached)** | **N/A** | N/A | N/A |
| **C. Matched Intersection** *(n=0)* | Matched Total (Uncached Raw API) | **N/A** | N/A | N/A |

---

## 3. Per-Task Trajectory Breakdown

| Task | CAI Status (Turns) | C++20 Status (Turns) | CAI Out / Err Tok | C++20 Out / Err Tok | CAI Cached / Uncached | C++20 Cached / Uncached |
| :--- | :---: | :---: | ---: | ---: | ---: | ---: |
| `E01_harmonic_threshold_count` | FAIL (3) | PASS (1) | **172** / 310 | 167 / 0 | **899** / 2212 | 433 / 461 |
| `E02_gcd_euclid` | PASS (1) | FAIL (3) | **63** / 0 | 387 / 68 | **462** / 491 | 708 / 1752 |
| `E03_vowel_count` | FAIL (3) | PASS (1) | **163** / 235 | 220 / 0 | **725** / 1814 | 397 / 426 |
| `E04_is_palindrome_str` | FAIL (3) | PASS (1) | **171** / 324 | 115 / 0 | **815** / 1920 | 281 / 306 |
| `E05_strictly_increasing` | FAIL (3) | PASS (1) | **260** / 392 | 117 / 0 | **989** / 2279 | 304 / 329 |
| `E06_piecewise_tax_sum` | FAIL (3) | FAIL (3) | **3072** / 4555 | 2112 / 122 | **8054** / 14813 | 2519 / 5836 |
| `E07_min_positive_or_default` | FAIL (3) | PASS (1) | **294** / 398 | 325 / 0 | **1049** / 2391 | 544 / 573 |
| `E08_polynomial_horner` | FAIL (3) | PASS (1) | **416** / 241 | 141 / 0 | **1047** / 2352 | 389 / 414 |
| `E09_extract_digits` | FAIL (3) | PASS (1) | **150** / 310 | 116 / 0 | **781** / 1857 | 288 / 312 |
| `E10_fizzbuzz_score` | FAIL (3) | FAIL (3) | **279** / 176 | 2634 / 125 | **890** / 2274 | 3044 / 6491 |

---

## 4. Error Category Histogram Across Failed Turns

- **CAI Error Codes:** `{"E_SYNTAX": 26, "E_TYPE": 1, "HIDDEN_TEST_FAIL": 1, "E_LEX": 186}`
- **C++20 Error Codes:** `{"HIDDEN_TEST_FAIL": 6, "CPP_COMPILE_ERR": 3}`
