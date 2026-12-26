# CAI v0.4.1 vs. C++20 — LLM Zero-Shot & Repair-Loop Benchmark (gemini-3.5-flash-lite)

- **Timestamp (UTC):** `2026-12-24T15:26:36Z`
- **Commit / Verifier:** `f7d6ef8` (`cai 0.4.1`)
- **Model:** `gemini-3.5-flash-lite` (`https://generativelanguage.googleapis.com/v1beta/openai/`)
- **Temperature / Max Tokens / Reasoning / Attempts:** `0.0` / `4096` / `default` / `k = 3` (`exec_timeout = 5.0s`)
- **C++20 Compiler Driver:** `msvc:cl.exe` (isolated `/c /diagnostics:caret` + shared C++20 hidden tests)
- **Tokenizer Accounting:** API `usage` with `tiktoken` (`o200k_base`) breakdown (`0` HTTP 429/503 errors, `0` `EMPTY_CODE` turns, `0` `HIDDEN_TEST_FAIL` turns)

> **v0.4.0 -> v0.4.1 Diagnostics Ablation (Identical 397-Token Cheatsheet Budget):** Across the unchanged `E11`–`E20` task prompts and hidden C++20 test suites at the exact same **397-token** (`o200k_base` & `cl100k_base`) Section 1 cheatsheet cost (`443`-token live system prompt), the generic v0.4.1 diagnostics and cheatsheet clarifications (`(_=return)`, `NUL-safe byte s[i]`, `to_str(x)` formatting, and point-free pipeline stage hints) improved CAI **`Pass@1` from `3/10 (30.0%)` to `5/10 (50.0%)`**, **`Pass@3` from `6/10 (60.0%)` to `9/10 (90.0%)`**, reduced **All-10 Generated Output from `3,523` to `2,172` tokens (`-40.8%` vs. C++20)**, flipped **All-10 Session Prompt-Cached Total from `+2.7%` (`6,213` vs. `6,047`) to `-14.5%` (`4,755` vs. `5,562`)**, cut `E16_reading` output from `847` to **`94` tokens**, and maintained **`0` `HIDDEN_TEST_FAIL`s** across both runs.

---

## 1. Accuracy & Repair Efficiency (10 Tasks)

| Metric | **CAI v0.4.1** | **C++20** | Delta / Note |
| :--- | ---: | ---: | :--- |
| **`Pass@1` (Zero-Shot)** | **5/10 (50.0%)** | 9/10 (90.0%) | `-4` tasks |
| **`Pass@3` (With Compiler Repair)** | **9/10 (90.0%)** | 10/10 (100.0%) | `-1` tasks |
| **Mean Attempts (Solved Tasks)** | **1.78** | 1.10 | Lower means fewer repair loops |
| **System-Prompt Cost** | `443` | `57` | Each distinct prompt counted once |
| **Mean Error-Feedback Tokens / Failed Turn** | **125.9** | 516.0 | **-75.6%** smaller diagnostics |

---

## 2. Three-Way Tokens-to-Green Accounting

| Aggregation Scope | Metric | **CAI v0.4.1** | **C++20** | CAI vs. C++20 |
| :--- | :--- | ---: | ---: | ---: |
| **A. All 10 Tasks Total** *(incl. failed retries)* | **Generated Output Tokens** | **2172** *(visible: 2172, think: 0, code: 1872)* | 3670 *(visible: 3670, think: 0, code: 2941)* | **-40.8%** |
| **A. All 10 Tasks Total** | **Pure Extracted Code Tokens** | **1872** | 2941 | **-36.3%** |
| **A. All 10 Tasks Total** | Error-Feedback Tokens Sent | **1105** | 516 | +114.1% |
| **A. All 10 Tasks Total** | **Total Tokens (Session Prompt-Cached)** | **4755** | 5562 | **-14.5%** |
| **A. All 10 Tasks Total** | Total Tokens (Per-Task Cached) | **8742** | 6075 | +43.9% |
| **A. All 10 Tasks Total** | Total Tokens (Uncached Raw API Sum) | **16856** | 7235 | +133.0% |
| **B. Mean per Solved Task** *(CAI n=9, C++ n=10)* | Mean Output Tokens-to-Green | **211.3** | 367.0 | **-42.4%** |
| **B. Mean per Solved Task** | Mean Total (Per-Task Cached) | **852.0** | 607.5 | +40.2% |
| **B. Mean per Solved Task** | Mean Total (Uncached Raw API) | **1571.1** | 723.5 | +117.2% |
| **C. Matched Intersection** *(Both Solved: n=9)* | **Matched Output Tokens** | **1902** | 2647 | **-28.1%** |
| **C. Matched Intersection** *(n=9)* | **Matched Pure Code Tokens** | **1640** | 2103 | **-22.0%** |
| **C. Matched Intersection** *(n=9)* | **Matched Total (Session Prompt-Cached)** | **4124** | 3902 | +5.7% |
| **C. Matched Intersection** *(n=9)* | Matched Total (Uncached Raw API) | **14140** | 4532 | +212.0% |

---

## 3. Per-Task Trajectory Breakdown

| Task | CAI Status (Turns) | C++20 Status (Turns) | CAI Out / Err Tok | C++20 Out / Err Tok | CAI Cached / Uncached | C++20 Cached / Uncached |
| :--- | :---: | :---: | ---: | ---: | ---: | ---: |
| `E11_paid_total` | FAIL (3) | PASS (2) | **270** / 263 | 1023 / 516 | **1074** / 2716 | 1717 / 2703 |
| `E12_departures` | PASS (1) | PASS (1) | **89** / 0 | 226 / 0 | **626** / 671 | 422 / 441 |
| `E13_cashflow` | PASS (1) | PASS (1) | **86** / 0 | 243 / 0 | **611** / 656 | 413 / 436 |
| `E14_visible` | PASS (1) | PASS (1) | **88** / 0 | 240 / 0 | **620** / 667 | 430 / 460 |
| `E15_error_text` | PASS (3) | PASS (1) | **370** / 257 | 405 / 0 | **1180** / 2995 | 594 / 610 |
| `E16_reading` | PASS (1) | PASS (1) | **94** / 0 | 532 / 0 | **643** / 691 | 712 / 731 |
| `E17_amplitude` | PASS (1) | PASS (1) | **59** / 0 | 129 / 0 | **614** / 655 | 309 / 321 |
| `E18_clip` | PASS (3) | PASS (1) | **336** / 189 | 317 / 0 | **1071** / 2704 | 512 / 532 |
| `E19_nearby` | PASS (2) | PASS (1) | **263** / 98 | 227 / 0 | **934** / 1729 | 438 / 454 |
| `E20_report` | PASS (3) | PASS (1) | **517** / 298 | 328 / 0 | **1369** / 3372 | 528 / 547 |

---

## 4. Error Category Histogram Across Failed Turns

- **CAI Error Codes:** `{"E_SYNTAX": 6, "E_NAME": 2, "E_TYPE": 4}`
- **C++20 Error Codes:** `{"CPP_COMPILE_ERR": 1}`

E11-E20 share specifications with the static corpus. Live prompts exclude reference implementations, mock answers and hidden cases.
