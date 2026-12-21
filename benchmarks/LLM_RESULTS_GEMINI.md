# CAI v0.3 vs. C++20 — LLM Zero-Shot & Repair-Loop Benchmark (gemini-3.5-flash-lite)

- **Timestamp (UTC):** `2026-12-20T21:32:14Z`
- **Model:** `gemini-3.5-flash-lite` (`https://generativelanguage.googleapis.com/v1beta/openai/`)
- **Temperature / Max Tokens / Reasoning / Attempts:** `0.0` / `4096` / `default` / `k = 3` (`exec_timeout = 5.0s`)
- **C++20 Compiler Driver:** `msvc:cl.exe` (isolated `/c /diagnostics:caret` + shared C++20 hidden tests)
- **Tokenizer Accounting:** API `usage` with `tiktoken` (`o200k_base`) breakdown

---

## 1. Accuracy & Repair Efficiency (10 Unseen Tasks)

| Metric | **CAI v0.3** | **C++20** | Delta / Note |
| :--- | ---: | ---: | :--- |
| **`Pass@1` (Zero-Shot)** | **8/10 (80.0%)** | 9/10 (90.0%) | `-1` tasks |
| **`Pass@3` (With Compiler Repair)** | **9/10 (90.0%)** | 10/10 (100.0%) | `-1` tasks |
| **Mean Attempts (Solved Tasks)** | **1.11** | 1.10 | Lower means fewer repair loops |
| **System-Prompt Cost (1x)** | `321` | `84` | Includes full CAI v0.3 cheatsheet |
| **Mean Error-Feedback Tokens / Failed Turn** | **119.0** | 32.0 | +271.9% larger diagnostics |

---

## 2. Three-Way Tokens-to-Green Accounting

| Aggregation Scope | Metric | **CAI v0.3** | **C++20** | CAI vs. C++20 |
| :--- | :--- | ---: | ---: | ---: |
| **A. All 10 Tasks Total** *(incl. failed retries)* | **Generated Output Tokens** | **668** *(visible: 668, think: 0, code: 602)* | 1990 *(visible: 1990, think: 0, code: 1604)* | **-66.4%** |
| **A. All 10 Tasks Total** | **Pure Extracted Code Tokens** | **602** | 1604 | **-62.5%** |
| **A. All 10 Tasks Total** | Error-Feedback Tokens Sent | **409** | 32 | +1178.1% |
| **A. All 10 Tasks Total** | **Total Tokens (Session Prompt-Cached)** | **2588** | 3524 | **-26.6%** |
| **A. All 10 Tasks Total** | Total Tokens (Per-Task Cached) | **5477** | 4280 | +28.0% |
| **A. All 10 Tasks Total** | Total Tokens (Uncached Raw API Sum) | **7435** | 5274 | +41.0% |
| **B. Mean per Solved Task** *(CAI n=9, C++ n=10)* | Mean Output Tokens-to-Green | **61.0** | 199.0 | **-69.3%** |
| **B. Mean per Solved Task** | Mean Total (Per-Task Cached) | **523.6** | 428.0 | +22.3% |
| **B. Mean per Solved Task** | Mean Total (Uncached Raw API) | **606.6** | 527.4 | +15.0% |
| **C. Matched Intersection** *(Both Solved: n=9)* | **Matched Output Tokens** | **549** | 1872 | **-70.7%** |
| **C. Matched Intersection** *(n=9)* | **Matched Pure Code Tokens** | **498** | 1511 | **-67.0%** |
| **C. Matched Intersection** *(n=9)* | **Matched Total (Session Prompt-Cached)** | **2144** | 3324 | **-35.5%** |
| **C. Matched Intersection** *(n=9)* | Matched Total (Uncached Raw API) | **5459** | 4975 | +9.7% |

---

## 3. Per-Task Trajectory Breakdown

| Task | CAI Status (Turns) | C++20 Status (Turns) | CAI Out / Err Tok | C++20 Out / Err Tok | CAI Cached / Uncached | C++20 Cached / Uncached |
| :--- | :---: | :---: | ---: | ---: | ---: | ---: |
| `E01_harmonic_threshold_count` | PASS (1) | PASS (1) | **51** / 0 | 168 / 0 | **535** / 562 | 434 / 453 |
| `E02_gcd_euclid` | PASS (1) | PASS (1) | **58** / 0 | 149 / 0 | **524** / 554 | 402 / 425 |
| `E03_vowel_count` | PASS (2) | PASS (1) | **104** / 150 | 94 / 0 | **648** / 1167 | 271 / 289 |
| `E04_is_palindrome_str` | FAIL (3) | PASS (1) | **119** / 259 | 118 / 0 | **765** / 1976 | 284 / 299 |
| `E05_strictly_increasing` | PASS (1) | PASS (1) | **47** / 0 | 122 / 0 | **451** / 474 | 309 / 324 |
| `E06_piecewise_tax_sum` | PASS (1) | PASS (1) | **105** / 0 | 229 / 0 | **599** / 634 | 514 / 544 |
| `E07_min_positive_or_default` | PASS (1) | PASS (1) | **54** / 0 | 207 / 0 | **478** / 508 | 426 / 452 |
| `E08_polynomial_horner` | PASS (1) | PASS (1) | **28** / 0 | 106 / 0 | **485** / 506 | 354 / 370 |
| `E09_extract_digits` | PASS (1) | PASS (1) | **28** / 0 | 119 / 0 | **416** / 445 | 291 / 309 |
| `E10_fizzbuzz_score` | PASS (1) | PASS (2) | **74** / 0 | 678 / 32 | **576** / 609 | 995 / 1809 |

---

## 4. Error Category Histogram Across Failed Turns

- **CAI Error Codes:** `{"E_SYNTAX": 3, "E_TYPE": 1}`
- **C++20 Error Codes:** `{"HIDDEN_TEST_FAIL": 1}`
