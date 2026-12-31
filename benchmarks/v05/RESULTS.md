# CAI v0.5 systems & algebraic suite (E21–E30) — static BPE benchmark

corpus_v05 contains reference implementations for E21-E30. The live LLM prompts share their specifications but never include these implementations, mock answers or hidden cases.

Measured with `tiktoken` 0.14.0 across 10 tasks in CAI, C++20, typed Python and untyped Python.
Full modules include embedded tests. Implementation counts retain imports, data definitions, contracts and external declarations, excluding the tests and test-only headers. Counts normalize line endings and trim trailing whitespace.

All **40/40** programs passed. Each CAI module passed static verification and was transpiled with `--with-tests`. Both native variants were compiled in Debug with assertions enabled. Both Python variants ran with assertions enabled.

One `cai 0.5.0` `check --ai-json` measurement per CAI module gave a mean of 0.635 ms, median 0.587 ms and range 0.412–1.083 ms. Timing excludes process startup and file I/O.

Compiler source SHA-256 `ba84e008ea865aeaf850b31fc672493ae75e793f8622cfd318ba4efbbdce82c9`.

Each language also ran 76 shared boundary cases and 20 seeded cases per task (seed 505). These checks are excluded from token counts. E21 runs 200,000 steps in Debug to verify tail-call optimization. Precondition and postcondition failures map to `std::invalid_argument` / `ValueError` and `std::logic_error` / `RuntimeError`.

## Totals

| Encoding | Scope | CAI | C++20 | Typed Python | Untyped Python | CAI vs C++20 | vs typed | vs untyped |
| --- | --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| `o200k_base` | Full | 3149 | 4444 | 2674 | 2452 | **-29.1%** | +17.8% | +28.4% |
| `o200k_base` | Implementation | 2606 | 3484 | 2088 | 1866 | **-25.2%** | +24.8% | +39.7% |
| `cl100k_base` | Full | 3141 | 4430 | 2643 | 2415 | **-29.1%** | +18.8% | +30.1% |
| `cl100k_base` | Implementation | 2600 | 3465 | 2058 | 1830 | **-25.0%** | +26.3% | +42.1% |

Negative values indicate fewer CAI tokens. Each file is encoded independently.

## Per-task counts for `o200k_base`

Each entry gives full / implementation tokens.

| Task | CAI | C++20 | Typed Python | Untyped Python |
| --- | ---: | ---: | ---: | ---: |
| `E21_lcg_orbit` | 241 / 198 | 333 / 260 | 217 / 161 | 208 / 152 |
| `E22_vm_eval` | 488 / 435 | 483 / 390 | 342 / 286 | 334 / 278 |
| `E23_parse_endpoint` | 463 / 403 | 611 / 503 | 366 / 299 | 357 / 290 |
| `E24_inventory_sync` | 202 / 155 | 342 / 253 | 205 / 157 | 176 / 128 |
| `E25_route_matrix` | 239 / 186 | 315 / 241 | 214 / 158 | 185 / 129 |
| `E26_leaderboard` | 131 / 80 | 298 / 223 | 145 / 93 | 126 / 74 |
| `E27_first_breach` | 134 / 89 | 271 / 183 | 137 / 87 | 117 / 67 |
| `E28_verify_packet` | 227 / 164 | 424 / 296 | 240 / 174 | 226 / 160 |
| `E29_kv_query` | 404 / 348 | 644 / 542 | 343 / 284 | 317 / 258 |
| `E30_critical_path` | 620 / 548 | 723 / 593 | 465 / 389 | 406 / 330 |

CAI wins count strictly shorter files. Break-even divides the one-time 520-token cheatsheet cost by mean full-module savings, rounded up to whole tasks. A dash means no positive mean savings.

| Compared with | Full wins | Implementation wins | Break-even tasks |
| --- | ---: | ---: | ---: |
| C++20 | 9 | 9 | 5 |
| Typed Python | 4 | 3 | — |
| Untyped Python | 0 | 0 | — |

## Per-task counts for `cl100k_base`

Each entry gives full / implementation tokens.

| Task | CAI | C++20 | Typed Python | Untyped Python |
| --- | ---: | ---: | ---: | ---: |
| `E21_lcg_orbit` | 238 / 195 | 330 / 257 | 209 / 153 | 200 / 144 |
| `E22_vm_eval` | 492 / 439 | 488 / 394 | 341 / 285 | 333 / 277 |
| `E23_parse_endpoint` | 460 / 400 | 608 / 500 | 363 / 296 | 354 / 287 |
| `E24_inventory_sync` | 199 / 154 | 338 / 248 | 200 / 153 | 171 / 124 |
| `E25_route_matrix` | 238 / 185 | 312 / 238 | 213 / 157 | 182 / 126 |
| `E26_leaderboard` | 131 / 80 | 296 / 221 | 144 / 92 | 123 / 71 |
| `E27_first_breach` | 134 / 89 | 271 / 182 | 136 / 86 | 116 / 66 |
| `E28_verify_packet` | 226 / 163 | 419 / 290 | 232 / 166 | 218 / 152 |
| `E29_kv_query` | 404 / 348 | 642 / 540 | 343 / 284 | 317 / 258 |
| `E30_critical_path` | 619 / 547 | 726 / 595 | 462 / 386 | 401 / 325 |

CAI wins count strictly shorter files. Break-even divides the one-time 518-token cheatsheet cost by mean full-module savings, rounded up to whole tasks. A dash means no positive mean savings.

| Compared with | Full wins | Implementation wins | Break-even tasks |
| --- | ---: | ---: | ---: |
| C++20 | 9 | 9 | 5 |
| Typed Python | 4 | 2 | — |
| Untyped Python | 0 | 0 | — |

## Reproduce

Build the Release compiler, then run from the project root.

```powershell
benchmarks\.venv\Scripts\python.exe benchmarks\run_token_benchmark.py --suite v05
```
