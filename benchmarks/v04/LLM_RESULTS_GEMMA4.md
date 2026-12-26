# CAI v0.4 vs. C++20 — LLM Zero-Shot & Repair-Loop Benchmark (gemma-4-31b-it)

- **Timestamp (UTC):** `2026-12-23T20:22:28Z`
- **Commit / Verifier:** `262de99` (`cai 0.4.0`)
- **Model:** `gemma-4-31b-it` (`https://generativelanguage.googleapis.com/v1beta/openai/`)
- **Temperature / Max Tokens / Reasoning / Attempts:** `0.0` / `4096` / `default` / `k = 3` (`exec_timeout = 5.0s`)
- **C++20 Compiler Driver:** `msvc:cl.exe` (isolated `/c /diagnostics:caret` + shared C++20 hidden tests)
- **Tokenizer Accounting:** API `usage` with `tiktoken` (`o200k_base`) breakdown (`0` `HIDDEN_TEST_FAIL` turns on both tracks)

> **Methodological Caveat (Endpoint Stability & v0.4.1 Exclusion):**
> 1. **Published v0.4.0 Run (`262de99`):** Executed on Google AI Studio Free Tier under heavy `HTTP 503` demand spikes (`50` internal exponential-backoff retries, `1` `-Resume` restart after `E15`, and `14` `EMPTY_CODE` turns — `8` CAI / `6` C++20 — consisting of four ~4K thinking runaways and ten premature mid-reasoning stream cutoffs). While pure extracted CAI code was **`-57.6%` smaller All-10** (`886` vs. `2,089`) and **`-51.1%` smaller Matched** (`775` vs. `1,585`), total generated output was `+9.8%` higher due to longer `<thought>` chains on unfamiliar CAI syntax (`21,590` vs. `17,916` thinking tokens).
> 2. **Follow-Up v0.4.1 Run (`f7d6ef8`):** A subsequent run on CAI v0.4.1 encountered severe Free-Tier SSE instability (`36` HTTP 503 retries and **`25` mid-reasoning SSE stream cutoffs** of `3`–`887` thinking tokens across both languages: `13` CAI / `12` C++20), dropping **unchanged C++20** from `Pass@3` `9/10` to `7/10` (with three 0-code C++20 tasks distorting token totals) and robbing CAI of 2–3 attempts on four tasks (`Pass@3` `6/10`). That degraded session is therefore excluded from headline token tables, while confirming **`0` `HIDDEN_TEST_FAIL`s**, zero-shot `E16_reading` (`51` code tokens), `E13_cashflow` recovery (`55` code tokens, zero `result`-in-`ens` errors), and direct `E20_report` recovery (`126` code tokens) via the new v0.4.1 point-free pipeline hint.

---

## 1. Accuracy & Repair Efficiency (10 Tasks)

| Metric | **CAI v0.4** | **C++20** | Delta / Note |
| :--- | ---: | ---: | :--- |
| **`Pass@1` (Zero-Shot)** | **5/10 (50.0%)** | 6/10 (60.0%) | `-1` tasks |
| **`Pass@3` (With Compiler Repair)** | **8/10 (80.0%)** | 9/10 (90.0%) | `-1` tasks |
| **Mean Attempts (Solved Tasks)** | **1.62** | 1.33 | Lower means fewer repair loops |
| **System-Prompt Cost** | `443` | `57` | Each distinct prompt counted once |
| **Mean Error-Feedback Tokens / Failed Turn** | **63.3** | 31.0 | +104.2% larger diagnostics |

---

## 2. Three-Way Tokens-to-Green Accounting

| Aggregation Scope | Metric | **CAI v0.4** | **C++20** | CAI vs. C++20 |
| :--- | :--- | ---: | ---: | ---: |
| **A. All 10 Tasks Total** *(incl. failed retries)* | **Generated Output Tokens** | **22547** *(visible: 957, think: 21590, code: 886)* | 20542 *(visible: 2626, think: 17916, code: 2089)* | +9.8% |
| **A. All 10 Tasks Total** | **Pure Extracted Code Tokens** | **886** | 2089 | **-57.6%** |
| **A. All 10 Tasks Total** | Error-Feedback Tokens Sent | **528** | 155 | +240.6% |
| **A. All 10 Tasks Total** | **Total Tokens (Session Prompt-Cached)** | **24553** | 22073 | +11.2% |
| **A. All 10 Tasks Total** | Total Tokens (Per-Task Cached) | **28540** | 22586 | +26.4% |
| **A. All 10 Tasks Total** | Total Tokens (Uncached Raw API Sum) | **50049** | 36293 | +37.9% |
| **B. Mean per Solved Task** *(CAI n=8, C++ n=9)* | Mean Output Tokens-to-Green | **2548.1** | 1814.1 | +40.5% |
| **B. Mean per Solved Task** | Mean Total (Per-Task Cached) | **3148.5** | 2014.3 | +56.3% |
| **B. Mean per Solved Task** | Mean Total (Uncached Raw API) | **5405.9** | 2564.0 | +110.8% |
| **C. Matched Intersection** *(Both Solved: n=7)* | **Matched Output Tokens** | **16151** | 13064 | +23.6% |
| **C. Matched Intersection** *(n=7)* | **Matched Pure Code Tokens** | **775** | 1585 | **-51.1%** |
| **C. Matched Intersection** *(n=7)* | **Matched Total (Session Prompt-Cached)** | **17685** | 14176 | +24.8% |
| **C. Matched Intersection** *(n=7)* | Matched Total (Uncached Raw API) | **32872** | 19424 | +69.2% |

---

## 3. Per-Task Trajectory Breakdown

| Task | CAI Status (Turns) | C++20 Status (Turns) | CAI Out / Err Tok | C++20 Out / Err Tok | CAI Cached / Uncached | C++20 Cached / Uncached |
| :--- | :---: | :---: | ---: | ---: | ---: | ---: |
| `E11_paid_total` | FAIL (3) | PASS (1) | **446** / 62 | 2053 / 0 | **1049** / 3158 | 2231 / 2249 |
| `E12_departures` | PASS (1) | PASS (1) | **2435** / 0 | 2415 / 0 | **2972** / 3018 | 2611 / 2630 |
| `E13_cashflow` | FAIL (3) | PASS (1) | **1716** / 62 | 1210 / 0 | **2303** / 3644 | 1380 / 1403 |
| `E14_visible` | PASS (1) | PASS (2) | **1486** / 0 | 894 / 31 | **2018** / 2066 | 1115 / 1406 |
| `E15_error_text` | PASS (3) | PASS (2) | **4862** / 188 | 4971 / 31 | **5603** / 15424 | 5191 / 9514 |
| `E16_reading` | PASS (3) | FAIL (3) | **4234** / 62 | 4215 / 62 | **4845** / 10375 | 4457 / 13217 |
| `E17_amplitude` | PASS (1) | PASS (2) | **476** / 0 | 356 / 31 | **1031** / 1073 | 567 / 785 |
| `E18_clip` | PASS (1) | PASS (1) | **1336** / 0 | 983 / 0 | **1882** / 1924 | 1178 / 1198 |
| `E19_nearby` | PASS (2) | PASS (1) | **2445** / 154 | 1375 / 0 | **3172** / 5655 | 1586 / 1602 |
| `E20_report` | PASS (1) | PASS (1) | **3111** / 0 | 2070 / 0 | **3665** / 3712 | 2270 / 2289 |

---

## 4. Error Category Histogram Across Failed Turns

- **CAI Error Codes:** `{"EMPTY_CODE": 8, "E_NAME": 1, "E_SYNTAX": 2}`
- **C++20 Error Codes:** `{"EMPTY_CODE": 6}`

E11-E20 share specifications with the static corpus. Live prompts exclude reference implementations, mock answers and hidden cases.
