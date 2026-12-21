# CAI v0.3 vs. C++20 — LLM Zero-Shot & Repair-Loop Benchmark (gemma-4-31b-it)

- **Timestamp (UTC):** `2026-12-21T14:22:48Z`
- **Model:** `gemma-4-31b-it` (`https://generativelanguage.googleapis.com/v1beta/openai/`)
- **Temperature / Max Tokens / Reasoning / Attempts:** `0.0` / `4096` / `default` / `k = 3` (`exec_timeout = 5.0s`)
- **C++20 Compiler Driver:** `msvc:cl.exe` (isolated `/c /diagnostics:caret` + shared C++20 hidden tests)
- **Tokenizer Accounting:** API `usage` with `tiktoken` (`o200k_base`) breakdown

---

## 1. Accuracy & Repair Efficiency (10 Unseen Tasks)

| Metric | **CAI v0.3** | **C++20** | Delta / Note |
| :--- | ---: | ---: | :--- |
| **`Pass@1` (Zero-Shot)** | **7/10 (70.0%)** | 8/10 (80.0%) | `-1` tasks |
| **`Pass@3` (With Compiler Repair)** | **7/10 (70.0%)** | 8/10 (80.0%) | `-1` tasks |
| **Mean Attempts (Solved Tasks)** | **1.00** | 1.00 | Lower means fewer repair loops |
| **System-Prompt Cost (1x)** | `321` | `84` | Includes full CAI v0.3 cheatsheet |
| **Mean Error-Feedback Tokens / Failed Turn** | **46.7** | 114.2 | **-59.1%** smaller diagnostics |

---

## 2. Three-Way Tokens-to-Green Accounting

| Aggregation Scope | Metric | **CAI v0.3** | **C++20** | CAI vs. C++20 |
| :--- | :--- | ---: | ---: | ---: |
| **A. All 10 Tasks Total** *(incl. failed retries)* | **Generated Output Tokens** | **20394** *(visible: 566, think: 19828, code: 523)* | 13079 *(visible: 2776, think: 10303, code: 2301)* | +55.9% |
| **A. All 10 Tasks Total** | **Pure Extracted Code Tokens** | **523** | 2301 | **-77.3%** |
| **A. All 10 Tasks Total** | Error-Feedback Tokens Sent | **319** | 623 | **-48.8%** |
| **A. All 10 Tasks Total** | **Total Tokens (Session Prompt-Cached)** | **22224** | 15204 | +46.2% |
| **A. All 10 Tasks Total** | Total Tokens (Per-Task Cached) | **25113** | 15960 | +57.3% |
| **A. All 10 Tasks Total** | Total Tokens (Uncached Raw API Sum) | **44641** | 21381 | +108.8% |
| **B. Mean per Solved Task** *(CAI n=7, C++ n=8)* | Mean Output Tokens-to-Green | **760.9** | 1153.6 | **-34.0%** |
| **B. Mean per Solved Task** | Mean Total (Per-Task Cached) | **1194.7** | 1369.2 | **-12.7%** |
| **B. Mean per Solved Task** | Mean Total (Uncached Raw API) | **1224.1** | 1389.8 | **-11.9%** |
| **C. Matched Intersection** *(Both Solved: n=7)* | **Matched Output Tokens** | **5326** | 8246 | **-35.4%** |
| **C. Matched Intersection** *(n=7)* | **Matched Pure Code Tokens** | **303** | 1481 | **-79.5%** |
| **C. Matched Intersection** *(n=7)* | **Matched Total (Session Prompt-Cached)** | **6437** | 9280 | **-30.6%** |
| **C. Matched Intersection** *(n=7)* | Matched Total (Uncached Raw API) | **8569** | 9933 | **-13.7%** |

---

## 3. Per-Task Trajectory Breakdown

| Task | CAI Status (Turns) | C++20 Status (Turns) | CAI Out / Err Tok | C++20 Out / Err Tok | CAI Cached / Uncached | C++20 Cached / Uncached |
| :--- | :---: | :---: | ---: | ---: | ---: | ---: |
| `E01_harmonic_threshold_count` | PASS (1) | PASS (1) | **1196** / 0 | 818 / 0 | **1680** / 1707 | 1084 / 1103 |
| `E02_gcd_euclid` | PASS (1) | PASS (1) | **462** / 0 | 1038 / 0 | **928** / 958 | 1291 / 1314 |
| `E03_vowel_count` | PASS (1) | PASS (1) | **399** / 0 | 679 / 0 | **793** / 821 | 856 / 874 |
| `E04_is_palindrome_str` | PASS (1) | PASS (1) | **1236** / 0 | 1004 / 0 | **1623** / 1650 | 1170 / 1185 |
| `E05_strictly_increasing` | FAIL (3) | PASS (1) | **8673** / 178 | 983 / 0 | **9255** / 18676 | 1170 / 1185 |
| `E06_piecewise_tax_sum` | PASS (1) | PASS (1) | **832** / 0 | 1211 / 0 | **1326** / 1361 | 1496 / 1526 |
| `E07_min_positive_or_default` | PASS (1) | PASS (1) | **888** / 0 | 2799 / 0 | **1312** / 1342 | 3018 / 3044 |
| `E08_polynomial_horner` | FAIL (3) | FAIL (3) | **497** / 72 | 209 / 62 | **1026** / 2609 | 519 / 1438 |
| `E09_extract_digits` | PASS (1) | PASS (1) | **313** / 0 | 697 / 0 | **701** / 730 | 869 / 887 |
| `E10_fizzbuzz_score` | FAIL (3) | FAIL (3) | **5898** / 69 | 3641 / 561 | **6469** / 14787 | 4487 / 8825 |

---

## 4. Error Category Histogram Across Failed Turns

- **CAI Error Codes:** `{"E_SYNTAX": 1, "HIDDEN_TEST_FAIL": 4, "EMPTY_CODE": 4}`
- **C++20 Error Codes:** `{"EMPTY_CODE": 5, "CPP_COMPILE_ERR": 1}`
