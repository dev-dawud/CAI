# CAI v0.4 domain suite (E11–E20) — static BPE benchmark

corpus_v04 contains reference implementations for E11-E20. The live LLM prompts share their specifications but never include these implementations, mock answers or hidden cases.

Measured with `tiktoken` 0.14.0 across 10 tasks in CAI, C++20, typed Python and untyped Python.
Full modules include embedded tests. Implementation counts retain imports, data definitions, contracts and external declarations, excluding the tests and test-only headers. Counts normalize line endings and trim trailing whitespace.

All **40/40** programs passed. Each CAI module passed static verification and was transpiled with `--with-tests`. Both native variants were compiled in Debug with assertions enabled. Both Python variants ran with assertions enabled.

One `cai 0.4.0` `check --ai-json` measurement per CAI module gave a mean of 0.357 ms, median 0.334 ms and range 0.254–0.586 ms. Timing excludes process startup and file I/O.

Compiler source SHA-256 `2b378dfdd91ccd43bd4dc1bcb42651b9ebcb9cbc8135ac7b4aa161b478e1452e`.

Each language also ran 56 shared boundary cases and 20 seeded cases per task (seed 404). These checks are excluded from token counts. E15 uses bytes in Python. E16 uses quarter steps from -100 to 100. E17 uses absolute tolerance 1e-12 and exact exception classes, mapping precondition and postcondition failures to Python `ValueError` and `RuntimeError` respectively.

## Totals

| Encoding | Scope | CAI | C++20 | Typed Python | Untyped Python | CAI vs C++20 | vs typed | vs untyped |
| --- | --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| `o200k_base` | Full | 1195 | 2066 | 1302 | 1170 | **-42.2%** | **-8.2%** | +2.1% |
| `o200k_base` | Implementation | 655 | 1299 | 740 | 608 | **-49.6%** | **-11.5%** | +7.7% |
| `cl100k_base` | Full | 1192 | 2048 | 1292 | 1149 | **-41.8%** | **-7.7%** | +3.7% |
| `cl100k_base` | Implementation | 652 | 1283 | 731 | 588 | **-49.2%** | **-10.8%** | +10.9% |

Negative values indicate fewer CAI tokens. Each file is encoded independently.

## Per-task counts for `o200k_base`

Each entry gives full / implementation tokens.

| Task | CAI | C++20 | Typed Python | Untyped Python |
| --- | ---: | ---: | ---: | ---: |
| `E11_paid_total` | 105 / 65 | 200 / 136 | 153 / 104 | 137 / 88 |
| `E12_departures` | 139 / 59 | 214 / 141 | 142 / 78 | 123 / 59 |
| `E13_cashflow` | 82 / 47 | 169 / 98 | 89 / 47 | 81 / 39 |
| `E14_visible` | 147 / 79 | 210 / 135 | 149 / 84 | 126 / 61 |
| `E15_error_text` | 107 / 61 | 229 / 151 | 106 / 48 | 99 / 41 |
| `E16_reading` | 86 / 30 | 179 / 97 | 97 / 35 | 88 / 26 |
| `E17_amplitude` | 84 / 51 | 131 / 71 | 100 / 60 | 95 / 55 |
| `E18_clip` | 114 / 67 | 212 / 128 | 132 / 78 | 121 / 67 |
| `E19_nearby` | 174 / 89 | 257 / 157 | 169 / 95 | 149 / 75 |
| `E20_report` | 157 / 107 | 265 / 185 | 165 / 111 | 151 / 97 |

CAI wins count strictly shorter files. Break-even divides the one-time 397-token cheatsheet cost by mean full-module savings, rounded up to whole tasks. A dash means no positive mean savings.

| Compared with | Full wins | Implementation wins | Break-even tasks |
| --- | ---: | ---: | ---: |
| C++20 | 10 | 10 | 5 |
| Typed Python | 8 | 8 | 38 |
| Untyped Python | 4 | 2 | — |

## Per-task counts for `cl100k_base`

Each entry gives full / implementation tokens.

| Task | CAI | C++20 | Typed Python | Untyped Python |
| --- | ---: | ---: | ---: | ---: |
| `E11_paid_total` | 103 / 63 | 198 / 134 | 148 / 102 | 130 / 84 |
| `E12_departures` | 141 / 60 | 214 / 141 | 144 / 77 | 122 / 55 |
| `E13_cashflow` | 82 / 47 | 166 / 95 | 88 / 46 | 80 / 38 |
| `E14_visible` | 147 / 79 | 208 / 134 | 149 / 84 | 124 / 59 |
| `E15_error_text` | 107 / 61 | 229 / 151 | 105 / 47 | 98 / 40 |
| `E16_reading` | 85 / 30 | 177 / 96 | 96 / 35 | 87 / 26 |
| `E17_amplitude` | 84 / 51 | 130 / 70 | 98 / 58 | 93 / 53 |
| `E18_clip` | 113 / 66 | 209 / 125 | 130 / 76 | 119 / 65 |
| `E19_nearby` | 174 / 89 | 255 / 155 | 170 / 96 | 148 / 74 |
| `E20_report` | 156 / 106 | 262 / 182 | 164 / 110 | 148 / 94 |

CAI wins count strictly shorter files. Break-even divides the one-time 397-token cheatsheet cost by mean full-module savings, rounded up to whole tasks. A dash means no positive mean savings.

| Compared with | Full wins | Implementation wins | Break-even tasks |
| --- | ---: | ---: | ---: |
| C++20 | 10 | 10 | 5 |
| Typed Python | 8 | 8 | 40 |
| Untyped Python | 4 | 2 | — |

## Reproduce

Build the Release compiler, then run from the project root.

```powershell
benchmarks\.venv\Scripts\python.exe benchmarks\run_token_benchmark.py --suite v04
```
