# CAI v0.2 vs. C++20 — LLM Zero-Shot & Repair-Loop Benchmark (huihui-qwen3.5-9b-abliterated)

- **Timestamp (UTC):** `2026-12-19T19:40:14Z`
- **Model:** `huihui-qwen3.5-9b-abliterated` (`http://localhost:1235/v1`)
- **Temperature / Max Tokens / Reasoning / Attempts:** `0.0` / `1024` / `default (enable_thinking=false)` / `k = 3` (`exec_timeout = 5.0s`)
- **C++20 Compiler Driver:** `msvc:cl.exe` (isolated `/c /diagnostics:caret` + shared C++20 hidden tests)
- **Tokenizer Accounting:** API `usage` with `tiktoken` (`o200k_base`) breakdown

---

## 1. Accuracy & Repair Efficiency (10 Unseen Tasks)

| Metric | **CAI v0.2** | **C++20** | Delta / Note |
| :--- | ---: | ---: | :--- |
| **`Pass@1` (Zero-Shot)** | **2/10 (20.0%)** | 8/10 (80.0%) | `-6` tasks |
| **`Pass@3` (With Compiler Repair)** | **2/10 (20.0%)** | 8/10 (80.0%) | `-6` tasks |
| **Mean Attempts (Solved Tasks)** | **1.00** | 1.00 | Lower means fewer repair loops |
| **System-Prompt Cost (1x)** | `276` | `84` | Includes full CAI v0.2 cheatsheet |
| **Mean Error-Feedback Tokens / Failed Turn** | **105.8** | 33.0 | +220.6% larger diagnostics |

---

## 2. Three-Way Tokens-to-Green Accounting

| Aggregation Scope | Metric | **CAI v0.2** | **C++20** | CAI vs. C++20 |
| :--- | :--- | ---: | ---: | ---: |
| **A. All 10 Tasks Total** *(incl. failed retries)* | **Generated Output Tokens** | **7338** *(think: 0, code: 6949)* | 2220 *(think: 0, code: 1938)* | +230.5% |
| **A. All 10 Tasks Total** | **Pure Extracted Code Tokens** | **6949** | 1938 | +258.6% |
| **A. All 10 Tasks Total** | Error-Feedback Tokens Sent | **1707** | 132 | +1193.2% |
| **A. All 10 Tasks Total** | **Total Tokens (Session Prompt-Cached)** | **10511** | 3854 | +172.7% |
| **A. All 10 Tasks Total** | Total Tokens (Per-Task Cached) | **12995** | 4610 | +181.9% |
| **A. All 10 Tasks Total** | Total Tokens (Uncached Raw API Sum) | **28339** | 7181 | +294.6% |
| **B. Mean per Solved Task** *(CAI n=2, C++ n=8)* | Mean Output Tokens-to-Green | **55.5** | 157.9 | **-64.8%** |
| **B. Mean per Solved Task** | Mean Total (Per-Task Cached) | **485.5** | 372.9 | +30.2% |
| **B. Mean per Solved Task** | Mean Total (Uncached Raw API) | **515.0** | 400.0 | +28.8% |
| **C. Matched Intersection** *(Both Solved: n=1)* | **Matched Output Tokens** | **49** | 153 | **-68.0%** |
| **C. Matched Intersection** *(n=1)* | **Matched Pure Code Tokens** | **47** | 135 | **-65.2%** |
| **C. Matched Intersection** *(n=1)* | **Matched Total (Session Prompt-Cached)** | **488** | 419 | +16.5% |
| **C. Matched Intersection** *(n=1)* | Matched Total (Uncached Raw API) | **519** | 447 | +16.1% |

---

## 3. Per-Task Trajectory Breakdown

| Task | CAI Status (Turns) | C++20 Status (Turns) | CAI Out / Err Tok | C++20 Out / Err Tok | CAI Cached / Uncached | C++20 Cached / Uncached |
| :--- | :---: | :---: | ---: | ---: | ---: | ---: |
| `E01_harmonic_threshold_count` | PASS (1) | PASS (1) | **49** / 0 | 153 / 0 | **488** / 519 | 419 / 447 |
| `E02_gcd_euclid` | PASS (1) | FAIL (3) | **62** / 0 | 393 / 68 | **483** / 511 | 714 / 1764 |
| `E03_vowel_count` | FAIL (3) | PASS (1) | **120** / 224 | 100 / 0 | **693** / 1743 | 277 / 306 |
| `E04_is_palindrome_str` | FAIL (3) | PASS (1) | **3072** / 218 | 117 / 0 | **3632** / 7626 | 283 / 308 |
| `E05_strictly_increasing` | FAIL (3) | PASS (1) | **3072** / 238 | 116 / 0 | **3669** / 7701 | 303 / 328 |
| `E06_piecewise_tax_sum` | FAIL (3) | PASS (1) | **294** / 264 | 272 / 0 | **1007** / 2472 | 557 / 589 |
| `E07_min_positive_or_default` | FAIL (3) | PASS (1) | **103** / 214 | 234 / 0 | **696** / 1787 | 453 / 482 |
| `E08_polynomial_horner` | FAIL (3) | PASS (1) | **198** / 80 | 168 / 0 | **690** / 1863 | 416 / 441 |
| `E09_extract_digits` | FAIL (3) | PASS (1) | **101** / 238 | 103 / 0 | **682** / 1720 | 275 / 299 |
| `E10_fizzbuzz_score` | FAIL (3) | FAIL (3) | **267** / 231 | 564 / 64 | **955** / 2397 | 913 / 2217 |

---

## 4. Error Category Histogram Across Failed Turns

- **CAI Error Codes:** `{"E_SYNTAX": 24, "HIDDEN_TEST_FAIL": 3}`
- **C++20 Error Codes:** `{"HIDDEN_TEST_FAIL": 6}`
