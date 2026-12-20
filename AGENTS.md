# AGENTS.md — Working on & with the CAI Repository

**CAI** (`CAI v0.3`) is a dependency-free C++20 static verifier and loop-fusing C++20 transpiler for `.cai` modules.

- **Writing or transpiling `.cai` programs?** Read [`skills/cai/SKILL.md`](skills/cai/SKILL.md) for the drop-in 295-token grammar cheatsheet, 3-step `--ai-json` repair workflow, and 1-way syntax rules.
- **Modifying the compiler or language spec?** Read [`SPEC.md`](SPEC.md) for the formal EBNF grammar, precedence table, and disambiguation rules.

---

## 1. Repository Layout

| Path | Purpose |
| :--- | :--- |
| `include/`, `src/` | Dependency-free C++20 lexer, recursive-descent parser, static type/contract analyzer, `--ai-json` diagnostics (`src/diag.cpp`), C++20 loop-fusing codegen, and `cai` CLI (`src/main.cpp`) |
| `tests/test_main.cpp` | Unit test suite (`cai_tests` via `ctest`) covering lexer, parser OOD hints, semantic analysis, 5-error `--ai-json` cap, and C++20 codegen |
| `skills/cai/SKILL.md` | Drop-in Agent Skill for Claude Code, Cursor, Codex, LM Studio, and other coding agents |
| `benchmarks/corpus/` | 10 semantically verified tasks across 4 variants (`.cai`, `.cpp`, `.typed.py`, `.untyped.py` — 40 executable files) |
| `benchmarks/run_token_benchmark.py` | Static `tiktoken` (`o200k_base` & `cl100k_base`) BPE token & semantic equivalence benchmark (`benchmarks/RESULTS.md`) |
| `benchmarks/run_llm_benchmark.py` | Live & offline `--mock` multi-turn compiler-repair benchmark (`E01`–`E10`, CAI v0.3 vs. C++20, `benchmarks/LLM_RESULTS.md`) |

---

## 2. Build, Test & CLI Commands

```powershell
# Configure & build Release binaries (MSVC /W4 /permissive- or GCC/Clang -Wall -Wextra -Wpedantic)
cmake -S . -B build
cmake --build build --config Release

# Run compiler unit tests (must pass 100%)
ctest --test-dir build -C Release --output-on-failure

# Verify a .cai file with single-line AI JSON diagnostics (< 1 ms)
.\build\Release\cai.exe check examples\first.cai --ai-json

# Transpile .cai to loop-fused C++20 (add --with-tests to emit an int main() test runner)
.\build\Release\cai.exe cpp examples\first.cai -o out.cpp
.\build\Release\cai.exe cpp examples\first.cai --with-tests -o out_tests.cpp
```

---

## 3. Benchmark Reproduction Commands

```powershell
# 1. Static 40-program semantic verification & BPE token count benchmark
benchmarks\.venv\Scripts\python.exe benchmarks\run_token_benchmark.py

# 2. Offline deterministic 2-turn compiler-repair self-test (no LLM server required; must pass 10/10)
benchmarks\.venv\Scripts\python.exe benchmarks\run_llm_benchmark.py --mock

# 3. Live evaluation against an OpenAI-compatible server (e.g. LM Studio, vLLM, llama.cpp, OpenAI)
benchmarks\.venv\Scripts\python.exe benchmarks\run_llm_benchmark.py --base-url http://localhost:1234/v1 --model auto
```

---

## 4. Strict Repository Rules

1. **English Only:** All C++ and Python source code, tests, comments, documentation, diagnostics, and Git commit messages must be written in English.
2. **Zero External C++ Dependencies & Zero Warnings:** Keep the compiler purely standard C++20 (`CMakeLists.txt`). Builds under MSVC `/W4 /permissive-` (and `-Wall -Wextra -Wpedantic`) must compile with **0 warnings**, and `ctest` must pass 100%.
3. **Preserve Diagnostic Budget:** Keep the 5-error cap and `"omitted": N` tail count in `DiagBag::format_ai_json` (`src/diag.cpp`) intact so malformed code never floods agent context windows.
4. **Benchmark Symmetry:** Do not modify task prompts, signatures, or hidden C++20 test suites in `benchmarks/llm_eval_tasks.py` when iterating on compiler diagnostics or cheatsheet wording so Run-to-Run comparisons with C++20 remain strictly fair and symmetric.
5. **Git Safety (SHA-256 Repo):** This Git repository uses the **SHA-256** object format. **Never force-push**, and do not push to remotes unless explicitly asked.
