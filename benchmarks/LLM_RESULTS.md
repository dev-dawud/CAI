# CAI v0.2 vs. C++20 — LLM Zero-Shot & Repair-Loop Benchmark (huihui-qwen3.5-9b-abliterated)

- **Timestamp (UTC):** `2026-12-17T20:17:08Z`
- **Model:** `huihui-qwen3.5-9b-abliterated` (`http://localhost:1235/v1`)
- **Temperature / Max Attempts:** `0.0` / `k = 3` (`exec_timeout = 5.0s`)
- **C++20 Compiler Driver:** `msvc:cl.exe` (isolated `/c /diagnostics:caret` + shared C++20 hidden tests)
- **Tokenizer Accounting:** API `usage` with `tiktoken` (`o200k_base`) breakdown

---

## 1. Accuracy & Repair Efficiency (10 Unseen Tasks)

| Metric | **CAI v0.2** | **C++20** | Delta / Note |
| :--- | ---: | ---: | :--- |
| **`Pass@1` (Zero-Shot)** | **0/10 (0.0%)** | 8/10 (80.0%) | `-8` tasks |
| **`Pass@3` (With Compiler Repair)** | **0/10 (0.0%)** | 8/10 (80.0%) | `-8` tasks |
| **Mean Attempts (Solved Tasks)** | **N/A** | 1.00 | Lower means fewer repair loops |
| **System-Prompt Cost (1x)** | `226` | `84` | Includes full CAI v0.2 cheatsheet |
| **Mean Error-Feedback Tokens / Failed Turn** | **105.7** | 40.5 | +161.0% larger diagnostics |

---

## 2. Three-Way Tokens-to-Green Accounting

| Aggregation Scope | Metric | **CAI v0.2** | **C++20** | CAI vs. C++20 |
| :--- | :--- | ---: | ---: | ---: |
| **A. All 10 Tasks Total** *(incl. failed retries)* | **Generated Output Tokens** | **3353** *(code: 3251)* | 4287 *(code: 3867)* | **-21.8%** |
| **A. All 10 Tasks Total** | Error-Feedback Tokens Sent | **2294** | 177 | +1196.0% |
| **A. All 10 Tasks Total** | **Total Tokens (Session Prompt-Cached)** | **7063** | 5966 | +18.4% |
| **A. All 10 Tasks Total** | Total Tokens (Per-Task Cached) | **9097** | 6722 | +35.3% |
| **A. All 10 Tasks Total** | Total Tokens (Uncached Raw API Sum) | **23109** | 11352 | +103.6% |
| **B. Mean per Solved Task** *(CAI n=0, C++ n=8)* | Mean Output Tokens-to-Green | **N/A** | 203.1 | N/A |
| **B. Mean per Solved Task** | Mean Total (Per-Task Cached) | **N/A** | 418.1 | N/A |
| **B. Mean per Solved Task** | Mean Total (Uncached Raw API) | **N/A** | 445.2 | N/A |
| **C. Matched Intersection** *(Both Solved: n=0)* | **Matched Output Tokens** | **N/A** | N/A | N/A |
| **C. Matched Intersection** *(n=0)* | **Matched Total (Session Prompt-Cached)** | **N/A** | N/A | N/A |
| **C. Matched Intersection** *(n=0)* | Matched Total (Uncached Raw API) | **N/A** | N/A | N/A |

---

## 3. Per-Task Trajectory Breakdown

| Task | CAI Status (Turns) | C++20 Status (Turns) | CAI Out / Err Tok | C++20 Out / Err Tok | CAI Cached / Uncached | C++20 Cached / Uncached |
| :--- | :---: | :---: | ---: | ---: | ---: | ---: |
| `E01_harmonic_threshold_count` | FAIL (3) | PASS (1) | **150** / 174 | 167 / 0 | **713** / 1854 | 433 / 461 |
| `E02_gcd_euclid` | FAIL (3) | FAIL (3) | **189** / 174 | 402 / 68 | **734** / 1869 | 723 / 1782 |
| `E03_vowel_count` | FAIL (3) | PASS (1) | **144** / 174 | 220 / 0 | **617** / 1575 | 397 / 426 |
| `E04_is_palindrome_str` | FAIL (3) | PASS (1) | **523** / 174 | 115 / 0 | **989** / 2292 | 281 / 306 |
| `E05_strictly_increasing` | FAIL (3) | PASS (1) | **381** / 280 | 117 / 0 | **970** / 2500 | 304 / 329 |
| `E06_piecewise_tax_sum` | FAIL (3) | PASS (1) | **282** / 224 | 470 / 0 | **905** / 2226 | 755 / 787 |
| `E07_min_positive_or_default` | FAIL (3) | PASS (1) | **165** / 174 | 279 / 0 | **668** / 1698 | 498 / 527 |
| `E08_polynomial_horner` | FAIL (3) | PASS (1) | **189** / 174 | 141 / 0 | **725** / 1833 | 389 / 414 |
| `E09_extract_digits` | FAIL (3) | PASS (1) | **90** / 176 | 116 / 0 | **559** / 1444 | 288 / 312 |
| `E10_fizzbuzz_score` | FAIL (3) | FAIL (3) | **1240** / 570 | 2260 / 109 | **2217** / 5818 | 2654 / 6008 |

---

## 4. Error Category Histogram Across Failed Turns

- **CAI Error Codes:** `{"E_SYNTAX": 45}`
- **C++20 Error Codes:** `{"HIDDEN_TEST_FAIL": 5, "CPP_COMPILE_ERR": 1}`
