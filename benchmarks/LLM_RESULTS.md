# CAI v0.2 vs. C++20 — LLM Zero-Shot & Repair-Loop Benchmark (huihui-qwen3.5-9b-abliterated)

- **Timestamp (UTC):** `2026-12-19T20:39:57Z`
- **Model:** `huihui-qwen3.5-9b-abliterated` (`http://localhost:1235/v1`)
- **Temperature / Max Tokens / Reasoning / Attempts:** `0.0` / `1024` / `default (enable_thinking=false)` / `k = 3` (`exec_timeout = 5.0s`)
- **C++20 Compiler Driver:** `msvc:cl.exe` (isolated `/c /diagnostics:caret` + shared C++20 hidden tests)
- **Tokenizer Accounting:** API `usage` with `tiktoken` (`o200k_base`) breakdown

---

## 1. Accuracy & Repair Efficiency (10 Unseen Tasks)

| Metric | **CAI v0.2** | **C++20** | Delta / Note |
| :--- | ---: | ---: | :--- |
| **`Pass@1` (Zero-Shot)** | **3/10 (30.0%)** | 8/10 (80.0%) | `-5` tasks |
| **`Pass@3` (With Compiler Repair)** | **5/10 (50.0%)** | 8/10 (80.0%) | `-3` tasks |
| **Mean Attempts (Solved Tasks)** | **1.80** | 1.00 | Lower means fewer repair loops |
| **System-Prompt Cost (1x)** | `286` | `84` | Includes full CAI v0.2 cheatsheet |
| **Mean Error-Feedback Tokens / Failed Turn** | **111.5** | 33.0 | +237.9% larger diagnostics |

---

## 2. Three-Way Tokens-to-Green Accounting

| Aggregation Scope | Metric | **CAI v0.2** | **C++20** | CAI vs. C++20 |
| :--- | :--- | ---: | ---: | ---: |
| **A. All 10 Tasks Total** *(incl. failed retries)* | **Generated Output Tokens** | **4495** *(think: 0, code: 4241)* | 2220 *(think: 0, code: 1938)* | +102.5% |
| **A. All 10 Tasks Total** | **Pure Extracted Code Tokens** | **4241** | 1938 | +118.8% |
| **A. All 10 Tasks Total** | Error-Feedback Tokens Sent | **1617** | 132 | +1125.0% |
| **A. All 10 Tasks Total** | **Total Tokens (Session Prompt-Cached)** | **7588** | 3854 | +96.9% |
| **A. All 10 Tasks Total** | Total Tokens (Per-Task Cached) | **10162** | 4610 | +120.4% |
| **A. All 10 Tasks Total** | Total Tokens (Uncached Raw API Sum) | **21939** | 7181 | +205.5% |
| **B. Mean per Solved Task** *(CAI n=5, C++ n=8)* | Mean Output Tokens-to-Green | **110.2** | 157.9 | **-30.2%** |
| **B. Mean per Solved Task** | Mean Total (Per-Task Cached) | **625.8** | 372.9 | +67.8% |
| **B. Mean per Solved Task** | Mean Total (Uncached Raw API) | **1152.0** | 400.0 | +188.0% |
| **C. Matched Intersection** *(Both Solved: n=4)* | **Matched Output Tokens** | **472** | 628 | **-24.8%** |
| **C. Matched Intersection** *(n=4)* | **Matched Pure Code Tokens** | **439** | 552 | **-20.5%** |
| **C. Matched Intersection** *(n=4)* | **Matched Total (Session Prompt-Cached)** | **1761** | 1276 | +38.0% |
| **C. Matched Intersection** *(n=4)* | Matched Total (Uncached Raw API) | **5221** | 1641 | +218.2% |

---

## 3. Per-Task Trajectory Breakdown

| Task | CAI Status (Turns) | C++20 Status (Turns) | CAI Out / Err Tok | C++20 Out / Err Tok | CAI Cached / Uncached | C++20 Cached / Uncached |
| :--- | :---: | :---: | ---: | ---: | ---: | ---: |
| `E01_harmonic_threshold_count` | PASS (1) | PASS (1) | **49** / 0 | 153 / 0 | **498** / 530 | 419 / 447 |
| `E02_gcd_euclid` | PASS (1) | FAIL (3) | **79** / 0 | 393 / 68 | **510** / 539 | 714 / 1764 |
| `E03_vowel_count` | PASS (3) | PASS (1) | **131** / 220 | 100 / 0 | **710** / 1784 | 277 / 306 |
| `E04_is_palindrome_str` | FAIL (3) | PASS (1) | **3072** / 204 | 117 / 0 | **3628** / 7638 | 283 / 308 |
| `E05_strictly_increasing` | FAIL (3) | PASS (1) | **117** / 234 | 116 / 0 | **720** / 1820 | 303 / 328 |
| `E06_piecewise_tax_sum` | PASS (3) | PASS (1) | **266** / 307 | 272 / 0 | **1032** / 2499 | 557 / 589 |
| `E07_min_positive_or_default` | FAIL (3) | PASS (1) | **227** / 219 | 234 / 0 | **835** / 2076 | 453 / 482 |
| `E08_polynomial_horner` | FAIL (3) | PASS (1) | **183** / 213 | 168 / 0 | **818** / 2080 | 416 / 441 |
| `E09_extract_digits` | PASS (1) | PASS (1) | **26** / 0 | 103 / 0 | **379** / 408 | 275 / 299 |
| `E10_fizzbuzz_score` | FAIL (3) | FAIL (3) | **345** / 220 | 564 / 64 | **1032** / 2565 | 913 / 2217 |

---

## 4. Error Category Histogram Across Failed Turns

- **CAI Error Codes:** `{"E_SYNTAX": 16, "E_TYPE": 1, "E_NAME": 5}`
- **C++20 Error Codes:** `{"HIDDEN_TEST_FAIL": 6}`
