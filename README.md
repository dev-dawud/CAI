# CAI v0.5.0 — a statically typed language for coding agents

CAI is an expression-only language with a dependency-free C++20 compiler. `cai check` verifies syntax, multi-file imports, types, match exhaustiveness and contract expressions without invoking a C++ compiler. `cai cpp` emits single-TU C++20 source with loop-fused pipelines, automatic tail-call optimization, and linear in-place map fold mutation.

## Quick example

```cai
type Panel = { label:str, area:float }
extern "<cmath>" fn edge(a:float)float = "std::sqrt" req a>=0.0

fn parse_panel(line:str)Option[Panel]
  = let parts = split(line, "=");
    if len(parts) != 2 then None
    else let a = parse_float(parts[1])?;
      if a < 0.0 then None else Some(Panel(parts[0], a))

fn describe(lines:[str])Option[str]
  = Some(join(
      lines
      | map parse_panel(_)?
      | sort_by _.label
      | map _.label + "=" + to_str(edge(_.area)),
      ", "))

test describe(["oak=9.0", "ash=2.25"]) == Some("ash=1.5, oak=3")
test describe(["bad"]) == None
```

- **Algebraic data & value semantics:** Immutable positional structs, tagged-union sum types (`type Tok = Num(int) | Eof`), built-in `Option[T]` and `Result[T, E]`, exhaustive 1-level `match`, postfix `?` error propagation, anonymous tuples, and ordered value maps `{K:V}` (`std::map`, deterministic `keys(m)` and componentwise `==`). Type dependencies remain strictly acyclic.
- **Loop-fused pipelines & TCO:** Pipelines over `[T]`, `a..b`, `str`, and fused `zip(xs, ys)` support `filter`, `map`, Schwartzian `sort_by`, `any`, `all`, `find`, `sum`, `count`, `min`, `max`, and `fold` (with alias-safe in-place map mutation). Direct self-tail recursion lowers automatically to a `while (true)` loop.
- **Strings, parsing & bitwise builtins:** NUL-safe byte `str` (`+`, `sub`, `split`, `join`, `contains`, `to_str`), locale-independent `<charconv>` `parse_int` / `parse_float`, and UB-free 64-bit integer bitwise builtins (`bit_and`, `bit_or`, `bit_xor`, `bit_not`, `shl`, logical `shr`).
- **Multi-file modules, CLI & C++20 interop:** Headerless relative `import "sub/mod.cai"` resolves an acyclic DAG into one C++20 translation unit, optional `fn main(args:[str])int` emits a standalone CLI entrypoint (`argv[1..argc]`), and `extern` binds standard or local C++20 headers with optional `req`/`ens` contract wrappers.
- **Contracts:** `req` preconditions throw `std::invalid_argument`; `ens` postconditions (`_` = return value) throw `std::logic_error`.

## Build and run

Use CMake 3.20 or newer and a C++20 compiler. On Windows, run these commands from a Visual Studio developer shell.

```powershell
cmake -S . -B build
cmake --build build --config Release
ctest --test-dir build -C Release --output-on-failure
.\build\Release\cai.exe check examples\first.cai --ai-json
.\build\Release\cai.exe cpp examples\first.cai --with-tests -o build\example.cpp
cl /nologo /std:c++20 /EHsc build\example.cpp /Fo:build\example.obj /Fe:build\example.exe
.\build\example.exe
```

Omit `--with-tests` for library code (no `main`) or standalone CLI executables (when the root module defines `fn main(args:[str])int`). `check` never executes CAI or validates native `extern` symbols. Compile and run tests against trusted headers in the target environment.

## Coding agents

The [agent guide](skills/cai/SKILL.md) and [language specification](SPEC.md) share a canonical first section. Its CAI v0.5 prompt body costs **520 tokens** in `o200k_base` and **518 tokens** in `cl100k_base`. Run `cai check file.cai --ai-json`, use the reported locations and hints to repair errors, then transpile and run the tests. JSON feedback is limited to five diagnostics plus an `omitted` count.

## Static benchmark — v0.4 domain tasks E11–E20

All 40 programs in [corpus_v04](benchmarks/corpus_v04/) passed embedded tests and shared checks covering 56 fixed cases and 200 seeded cases per language. The corpus contains reference implementations for the same task specifications as the v0.4 LLM suite. Live prompts exclude reference implementations, mock responses and hidden cases.

| Encoding | Scope | CAI | C++20 | Typed Python | Untyped Python |
| --- | --- | ---: | ---: | ---: | ---: |
| `o200k_base` | Full module | 1,195 | 2,066 | 1,302 | 1,170 |
| `o200k_base` | Implementation | 655 | 1,299 | 740 | 608 |
| `cl100k_base` | Full module | 1,192 | 2,048 | 1,292 | 1,149 |
| `cl100k_base` | Implementation | 652 | 1,283 | 731 | 588 |

On `o200k_base`, full CAI modules used **42.2% fewer tokens than C++20**, **8.2% fewer than typed Python** and **2.1% more than untyped Python**. Implementation counts include required declarations, imports and contracts. Full modules also include tests. These totals describe ten reference solutions per language. They do not measure model accuracy or API usage.

See the [verified report](benchmarks/v04/RESULTS.md) and [machine-readable results](benchmarks/v04/results.json) for per-task counts, methodology and verifier timing.

## Live LLM benchmark — v0.4 domain tasks E11–E20

Evaluated on the **10 unseen domain tasks (`E11`–`E20`)** against shared hidden C++20 boundary and exception-contract test suites (`temperature = 0.0`, `max_tokens = 4096`, `reasoning = default`, `k = 3` max repair attempts, MSVC `cl.exe /std:c++20` driver). The live CAI v0.4 system prompt costs `443` `o200k_base` tokens (the 397-token v0.4 cheatsheet plus task instructions) versus `57` tokens for C++20.

| Model & Mode | CAI Build | `Pass@1` (CAI vs. C++20) | `Pass@3` (CAI vs. C++20) | All-10 Output Tokens (CAI vs. C++20) | All-10 Pure Code Delta | All-10 Session Prompt-Cached Delta | Matched Output / Code Delta | Full Report |
| :--- | :---: | :---: | :---: | ---: | ---: | ---: | ---: | :--- |
| **`Gemini 3.5 Flash Lite`** *(`gemini-3.5-flash-lite`, No-Think / `0` reasoning)* | v0.4.1 (`f7d6ef8`) | `5/10` vs. `9/10` | **`9/10`** vs. `10/10` | **`2,172`** vs. `3,670` (**-40.8%**) | **-36.3%** *(`1,872` vs. `2,941`)* | **-14.5%** *(`4,755` vs. `5,562`)* | **-28.1%** / **-22.0%** *(n=9)* | [MD](benchmarks/v04/LLM_RESULTS_GEMINI.md) · [JSON](benchmarks/v04/LLM_RESULTS_GEMINI.json) |
| **`Gemma 4 31B`** *(`gemma-4-31b-it`, Default Thinking)* | v0.4.0 (`262de99`) | `5/10` vs. `6/10` | **`8/10`** vs. `9/10` | `22,547` vs. `20,542` (+9.8%) | **-57.6%** *(`886` vs. `2,089`)* | +11.2% *(`24,553` vs. `22,073`)* | +23.6% / **-51.1%** *(n=7)* | [MD](benchmarks/v04/LLM_RESULTS_GEMMA4.md) · [JSON](benchmarks/v04/LLM_RESULTS_GEMMA4.json) |

Three methodological points apply to these domain runs:

- **Zero behavioral escapes (`0` `HIDDEN_TEST_FAIL`):** Every CAI candidate across both models that passed `cai check --ai-json` and C++20 compilation passed all hidden boundary and contract checks on first execution.
- **v0.4.0 -> v0.4.1 diagnostics & cheatsheet ablation (`gemini-3.5-flash-lite`, 0 HTTP errors):** At the identical **397-token** cheatsheet budget (`443`-token system prompt) and unchanged `E11`–`E20` task prompts and hidden tests, CAI v0.4.1 raised `Pass@1` from `3/10` to **`5/10`** and `Pass@3` from `6/10` to **`9/10`**, cut All-10 output from `3,523` to **`2,172` tokens** (**-40.8%** vs. C++20), flipped All-10 Session Prompt-Cached Total from `+2.7%` to **`-14.5%`** net vs. C++20, and reduced `E16_reading` output from `847` to **`94` tokens**.
- **Thinking overhead & Free-Tier endpoint caveats (`gemma-4-31b-it`):** Pure extracted CAI code was **-57.6%** smaller All-10 (**-51.1%** matched, visible output **-63.6%**), whereas total generated output was `+9.8%` higher due to longer `<thought>` chains on unfamiliar CAI syntax (`21,590` vs. `17,916` thinking tokens) and Free-Tier instability (`50` internal HTTP 503 retries, `1` `-Resume` restart, and `8` CAI / `6` C++20 `EMPTY_CODE` truncations). A subsequent v0.4.1 run (`f7d6ef8`) hit `25` Free-Tier mid-reasoning SSE stream cutoffs across both languages (dropping unchanged C++20 from `9/10` to `7/10` with three 0-code tasks) and is excluded from the headline table, while confirming `0` `HIDDEN_TEST_FAIL` and direct `E20_report` recovery via the new v0.4.1 point-free pipeline hint.

## Reproduce the benchmarks

Python 3.10+ and `tiktoken` are needed only for benchmarks and documentation tests.

```powershell
python -m venv benchmarks\.venv
$python = "benchmarks\.venv\Scripts\python.exe"
& $python -m pip install -r benchmarks\requirements.txt
& $python -m unittest discover -s benchmarks/tests -v
& $python benchmarks\run_token_benchmark.py --suite all
& $python benchmarks\run_llm_benchmark.py --mock --suite v03
& $python benchmarks\run_llm_benchmark.py --mock --suite v04
& $python benchmarks\run_llm_benchmark.py --mock --suite all
```

Both runners default to `v03`. Static `v03` uses the original ten algorithmic programs. The LLM `v03` suite uses separate tasks E01–E10 and a [frozen v0.3 prompt](benchmarks/prompts/cai_v03.txt). `v04` selects E11–E20 with the [frozen v0.4 prompt](benchmarks/prompts/cai_v04.txt). `all` preserves each suite's prompt and reports results by suite. The session cache estimate counts each distinct system prompt once.

Reports default to fresh directories under `build/benchmark_reports/`. To regenerate the published domain report, run `benchmarks\.venv\Scripts\python.exe benchmarks\run_token_benchmark.py --suite v04 --output-dir benchmarks/v04`. Historical report paths are protected.

For an offline repair check, add `--mock`. A live evaluation sends prompts to the configured endpoint and compiles and executes model-generated native code. Run it in an isolated environment. The following example targets a local OpenAI-compatible server.

```powershell
& $python benchmarks\run_llm_benchmark.py --suite v04 --base-url http://localhost:1234/v1 --model auto --output-md build\domain.md
```

Use `--tasks E19,E20` to filter the selected suite. Resume a compatible run with the same options and `--resume`. The optional [Gemini launcher](benchmarks/run_gemini_benchmark.ps1) accepts `-Suite v03`, `-Suite v04` and `-Suite all`.

## Release history

- **v0.1–v0.2** introduced the verifier, fused pipelines, half-open ranges, grouped tests and repair benchmark.
- **v0.3–v0.3.1** added folds, checked indexing, postconditions, parser limits, identifier sanitization and UTF-8 diagnostic handling.
- **v0.4–v0.4.1** added value structs, tuples, five string builtins, C++20 interop, domain benchmarks (`E11`–`E20`), targeted `ens`/point-free/keyword repair hints and isolated `extern` compile-error feedback.
- **v0.5.0** adds automatic tail-call optimization (TCO), nominal sum types, `Option[T]`/`Result[T, E]`, exhaustive `match`, postfix `?`, strict `parse_int`/`parse_float`, deterministic value maps `{K:V}` with linear in-place `fold` mutation, `find`/`zip`/`sort_by`, 64-bit bitwise builtins, headerless multi-file `import`, and `fn main(args:[str])int`.

## Historical static results — v0.1 to v0.3

The original 40-program corpus and [historical report](benchmarks/RESULTS.md) are frozen. The v0.3 cheatsheet used 295 `o200k_base` tokens and 294 `cl100k_base` tokens.

| Scope & Tokenizer | CAI v0.1 | **CAI v0.3** | v0.3 vs. v0.1 | C++20 | Typed Py | Untyped Py | v0.3 vs. C++20 | v0.3 vs. Typed Py | v0.3 vs. Untyped Py |
| :--- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| **Full Module (Code + Tests)** `o200k_base` | 822 | **755** | **-67 (-8.2%)** | 1406 | 853 | 773 | **-46.3%** | **-11.5%** | **-2.3%** |
| **Functions & Contracts Only** `o200k_base` | 430 | **418** | **-12 (-2.8%)** | 860 | 468 | 388 | **-51.4%** | **-10.7%** | +7.7% |
| **Full Module (Code + Tests)** `cl100k_base` | 818 | **753** | **-65 (-8.0%)** | 1394 | 849 | 769 | **-46.0%** | **-11.3%** | **-2.1%** |
| **Functions & Contracts Only** `cl100k_base` | 429 | **417** | **-12 (-2.8%)** | 848 | 467 | 387 | **-50.8%** | **-10.7%** | +7.8% |

## Historical live evaluations (E01-E10)

Evaluated on **10 unseen algorithmic tasks (`E01`–`E10`)** against identical hidden C++20 test suites (`temperature = 0.0`, `k = 3` max repair attempts, MSVC `cl.exe /std:c++20` driver). No task prompts, signatures, or hidden test cases were changed across runs.

| Model & Mode | CAI Spec | `Pass@1` (CAI vs. C++20) | `Pass@3` (CAI vs. C++20) | All-10 Output Tokens (CAI vs. C++20) | Matched Output Delta | Matched Pure Code Delta | Matched Session Prompt-Cached Delta | Full Report |
| :--- | :---: | :---: | :---: | ---: | ---: | ---: | ---: | :--- |
| **`Qwen3.5-9B`** *(Q4_K_S local, No-Think)* | v0.2 | `3/10` vs. `8/10` | `5/10` vs. `8/10` | `4,495` vs. `2,220` (+102.5%) | **-24.8%** *(n=4)* | **-20.5%** *(n=4)* | +38.0% *(n=4)* | [LLM_RESULTS.md](benchmarks/LLM_RESULTS.md) |
| **`Gemma 4 31B`** *(`gemma-4-31b-it`, Default Thinking)* | v0.3 | `7/10` vs. `8/10` | `7/10` vs. `8/10` | `20,394` vs. `13,079` (+55.9%) | **-35.4%** *(n=7)* | **-79.5%** *(n=7)* | **-30.6%** *(n=7)* | [LLM_RESULTS_GEMMA4.md](benchmarks/LLM_RESULTS_GEMMA4.md) |
| **`Gemini 3.5 Flash Lite`** *(`gemini-3.5-flash-lite`, No-Think / `0` reasoning)* | v0.3 | **`8/10`** vs. `9/10` | **`9/10`** vs. `10/10` | **`668`** vs. `1,990` (**-66.4%**) | **-70.7%** *(n=9)* | **-67.0%** *(n=9)* | **-35.5%** *(n=9)* | [LLM_RESULTS_GEMINI.md](benchmarks/LLM_RESULTS_GEMINI.md) |

Two factors affect interpretation of these historical runs.

- The Gemini E04 failure followed a slicing hint that produced a list of strings. CAI v0.4 supports substring extraction with `sub(s,start,end)`.
- The Gemma totals include two attempts with about 4,000 reasoning tokens each. Transient HTTP 503 responses also interrupted streams on both language tracks.
