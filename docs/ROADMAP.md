# CAI Roadmap: v0.4.1 → v0.5 → v0.6 → v1.0 → v1.1

This document serves as the persistent architectural roadmap across development sessions for **CAI** (`dev-dawud/CAI`), a dependency-free C++20 static verifier and loop-fusing C++20 transpiler designed for coding agents.

---

## 1. Current Verified Baseline — CAI v0.4.1 (`150be4a`)

### Language & Compiler Footprint
- **Toolchain:** Zero external C++ dependencies (`CMakeLists.txt`, pure standard C++20, `0` warnings under MSVC `/W4 /permissive-` and GCC/Clang `-Wall -Wextra -Wpedantic`).
- **Core Surface:** Expression-only, immutable 1-way syntax (`int`, `float`, `bool`, NUL-safe byte `str`, `[T]`, anonymous tuples `(A, B)`, acyclic positional value structs `type Name = { f:T }`), half-open ranges `a..b`, `let x = e; body`, `if c then a else b`, 9 paren-free pipeline stages (`filter`, `map`, `any`, `all`, `sum`, `count`, `min`, `max`, `fold(init) expr`), 6 builtins (`len`, `sub`, `split`, `join`, `contains`, `to_str`), runtime contracts (`req` -> `std::invalid_argument`, `ens` with `_` return binding -> `std::logic_error`), C++20 header interop (`extern "<header>" fn ... [= "symbol"] [req ...] [ens ...]`), and embedded `test` declarations.
- **Cheatsheet Prompt Budget:** **397 BPE tokens** in both `o200k_base` and `cl100k_base` (`tiktoken` `0.14.0`, byte-identical across [`SPEC.md`](../SPEC.md) Section 1 and [`skills/cai/SKILL.md`](../skills/cai/SKILL.md); `443`-token live system prompt vs. `57` tokens for C++20).
- **Static Verifier Latency (`cai check --ai-json`):** **`< 0.4 ms`** per module (`0.083 ms` mean on the `v0.3` algorithmic corpus; `0.357 ms` mean / `0.334 ms` median on the published `v0.4` domain report; `0.320 ms` mean on `v0.4.1`), capped at 5 diagnostics plus `"omitted": N`.

### Verified Static BPE Benchmarks (`o200k_base`, 80/80 Programs Verified)
| Suite | Scope | CAI | C++20 | Typed Python | Untyped Python | CAI vs. C++20 | CAI vs. Typed Py | Uncached Break-Even vs. C++20 |
| :--- | :--- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| **`v0.3` (`01`–`10`, 295-tok prompt)** | Full Module | **755** | 1,406 | 853 | 773 | **-46.3%** | **-11.5%** | 5 tasks |
| **`v0.3` (`01`–`10`)** | Implementation | **418** | 860 | 468 | 388 | **-51.4%** | **-10.7%** | — |
| **`v0.4` (`E11`–`E20`, 397-tok prompt)** | Full Module | **1,195** | 2,066 | 1,302 | 1,170 | **-42.2%** | **-8.2%** | 5 tasks |
| **`v0.4` (`E11`–`E20`)** | Implementation | **655** | 1,299 | 740 | 608 | **-49.6%** | **-11.5%** | — |

### Verified Live LLM Repair-Loop Benchmarks (`temperature = 0.0`, `k = 3`, MSVC `cl.exe /std:c++20`)
| Suite | Model & Mode | CAI Build | `Pass@1` (CAI / C++) | `Pass@3` (CAI / C++) | All-10 Output Delta | All-10 Pure Code Delta | All-10 Session Cached Delta | CAI `HIDDEN_TEST_FAIL` |
| :--- | :--- | :---: | :---: | :---: | ---: | ---: | ---: | ---: |
| **`v0.3` (`E01`–`E10`)** | `gemini-3.5-flash-lite` (No-Think) | v0.3 | `8/10` / `9/10` | **`9/10`** / `10/10` | **-66.4%** *(`668` vs `1,990`)* | **-62.5%** *(`602` vs `1,604`)* | **-26.6%** *(`2,588` vs `3,524`)* | **0** |
| **`v0.3` (`E01`–`E10`)** | `gemma-4-31b-it` (Default Thinking) | v0.3 | `7/10` / `8/10` | **`7/10`** / `8/10` | +55.9% *(Matched **-35.4%**)* | **-77.3%** *(`523` vs `2,301`)* | +46.2% *(Matched **-30.6%**)* | **0** |
| **`v0.4` (`E11`–`E20`)** | `gemini-3.5-flash-lite` (No-Think) | **v0.4.1** (`f7d6ef8`) | `5/10` / `9/10` | **`9/10`** / `10/10` | **-40.8%** *(`2,172` vs `3,670`)* | **-36.3%** *(`1,872` vs `2,941`)* | **-14.5%** *(`4,755` vs `5,562`)* | **0** |
| **`v0.4` (`E11`–`E20`)** | `gemma-4-31b-it` (Default Thinking) | v0.4.0 (`262de99`) | `5/10` / `6/10` | **`8/10`** / `9/10` | +9.8% *(vis **-63.6%**)* | **-57.6%** *(`886` vs `2,089`)* | +11.2% *(`24,553` vs `22,073`)* | **0** |

Key empirical invariant: across every verified live evaluation on `E11`–`E20`, CAI recorded **`0` `HIDDEN_TEST_FAIL` turns**—every candidate passing `cai check --ai-json` and C++20 compilation passed 100% of hidden boundary and contract tests on first execution.

---

## 2. Phase v0.5 — Language Completeness (`<= ~520` BPE Token Cheatsheet Target)

**Design Principle:** Close the core expressiveness gaps separating CAI from standalone systems/service workloads while strictly preserving CAI's **1-way expression-only philosophy**, zero external C++ dependencies, sub-millisecond `cai check`, and a hard Section 1 cheatsheet ceiling of **`<= ~520` `o200k_base` BPE tokens** (~`+120` tokens total across v0.5a–v0.5c).

### Phase v0.5a — Tail-Call Optimization, Algebraic Sum Types & Fallible Parsing (~`+55` BPE tokens)
1. **Automatic Tail-Call Optimization (TCO) in `src/codegen.cpp` (`0` new keywords, `0` cheatsheet tokens):**
   - Detect direct self-recursion in tail positions (`if/then/else` branches, `let` bodies, and `match` arms) and lower the function body into a `while (true)` loop with simultaneous temporary-backed parameter updates and `continue;`.
   - Unlocks arbitrary unbounded state machines, scanners, numeric solvers, and request loops in `O(1)` stack space without adding imperative `while`/`for`/`break`/`continue` constructs or mutable variables.
2. **Sum Types (Tagged Unions), `Option[T]` / `Result[T, E]` & Exhaustive `match`:**
   - Extend `type` with tagged union variants: `type Token = Num(int) | Word(str) | Eof` (lowered to `std::variant` + generated value equality).
   - **Explicit Recursion Rule (Resolving Tree/JSON Value Types):** Direct inline value cycles (infinite `sizeof`, e.g., `type Bad = Wrap(Bad)` or mutually inline structs/tuples) remain unconditionally rejected (`E_TYPE`). In v0.5a, evaluate allowing **container-indirect recursion** exclusively through heap-backed `[T]` and `{K:T}` (`std::vector` / `std::map`, emitted via C++20 forward struct wrappers + out-of-line `operator==`); if rejected to keep type graphs strictly acyclic, recursive trees (such as v1.0 Tier 2 `json.cai`) standardize on a flat arena-index `[JsonNode]` layout.
   - Provide built-in parameterized sum types `Option[T]` (`Some(T) | None`, lowered to `std::optional<T>`) and `Result[T, E]` (`Ok(T) | Err(E)`, lowered to a two-arm tagged value struct/variant), plus optional postfix `?` early-return propagation inside `Option`/`Result`-returning functions (eliminating Go-style `if err != nil` repetition; see [`RESEARCH_v1_1_AI_NATIVE.md`](RESEARCH_v1_1_AI_NATIVE.md) Section 3).
   - Add expression-oriented exhaustive `match expr { Variant(a, b) => body, _ => fallback }` with compile-time exhaustiveness and unreachable-arm diagnostics (`E_MATCH`).
3. **Fallible Scalar Parsing Builtins:**
   - Add locale-independent `parse_int(s:str)Option[int]` and `parse_float(s:str)Option[float]` backed by `<charconv>` (`std::from_chars`, rejecting partial trailing garbage and non-finite floats), so untrusted CLI/network text never requires C++ exceptions for normal validation.

### Phase v0.5b — Associative Maps, Curated Pipeline Extensions & Bitwise Builtins (~`+35` BPE tokens)
1. **Immutable / Move-Optimized Value Maps (`{K:V}`):**
   - Add homogeneous map type `{K:V}` where `K` is an orderable key type (`int`, `float` excluding `NaN` or restricted to `int`/`str`/`bool`/tuples thereof—preferring deterministic keys `int`, `str`, `bool` lowered to `std::map<K, V>` so componentwise `==`/`!=` and deterministic iteration work out-of-the-box without custom hash specializations).
   - Minimal functional map surface (`{k1: v1, k2: v2}`, contextual empty `{:}`, `get(m, k) -> Option[V]`, `has(m, k) -> bool`, `put(m, k, v) -> {K:V}`, `del(m, k) -> {K:V}`, `keys(m) -> [K]`, `len(m) -> int`), with C++20 rvalue-move fast paths when updating temporaries or `fold` accumulators (`fold({:}) put(acc, k, v)` mutates `cai_acc` in-place in generated C++20!).
2. **Minimal High-Value Pipeline Extensions (Strict Anti-Bloat Audit):**
   - Evaluate exactly three candidates against static BPE savings and LLM zero-shot confusion risk:
     - `find P` (terminal stage `[T]/str -> Option[T]`, fusing into an early-break loop).
     - `zip(xs, ys)` (builtin `([A], [B]) -> [(A, B)]` truncating to `min(len(xs), len(ys))`, matching `split`/`join` builtin call syntax so pipeline stage keywords do not proliferate).
     - `sort_by E` (stage `[T] -> [T]` where `E` evaluates to `int`, `float`, or `str` using `std::stable_sort`).
   - Reject any extension that fails to pay back its cheatsheet BPE cost or overlaps existing 1-line expressions.
3. **Bitwise Operations via Builtins (Preserving `|` Exclusively for Pipelines):**
   - Because `|` is CAI's pipeline operator (and adding `&`, `^`, `~`, `<<`, `>>` would expand the precedence table from 12 to 15+ levels, inviting LLM precedence errors), expose 64-bit bitwise operations as inline builtins: `bit_and(a, b)`, `bit_or(a, b)`, `bit_xor(a, b)`, `bit_not(a)`, `shl(a, n)`, `shr(a, n)` (arithmetic/logical unsigned shift explicitly specified, with `req 0 <= n < 64` bounds check).

### Phase v0.5c — Multi-File Modules (`import`) & CLI Entry Point (`fn main`) (~`+30` BPE tokens)
1. **Headerless Multi-File `import` System:**
   - Support top-level `import "path/to/mod.cai"` (clean relative paths under the project root, reusing `extern`'s path allowlist: no `..`, no leading `/`).
   - Compiler resolves the import DAG in memory, rejects import cycles (`E_IMPORT`) with the exact cycle chain, verifies all imported modules in a single `< 1 ms` pass, and transpiles the closed module graph into one self-contained C++20 translation unit (zero `.h`/`.cpp` duplication, zero C++ ODR mismatches).
   - Keep visibility simple (all top-level `type`/`fn` declarations in an imported module are callable, or optional `pub` only if empirical collisions warrant it).
2. **Standard Executable Entry Point (`fn main(args:[str])int`):**
   - Recognize `fn main(args:[str])int` as the program entry point when transpiling standalone executables (`cai cpp app.cai -o app.cpp`), generating C++20 `int main(int argc, char* argv[])` that packs `argv[1..argc]` into `std::vector<std::string>` and returns the exit code.
   - `cai cpp --with-tests` continues to emit a dedicated test runner over all `test` declarations across the root module (ignoring `fn main` during test runs so executable modules can carry inline unit tests, just like Go and Rust).

---

## 3. Phase v0.6 — Polish, Agent Ergonomics & Benchmark Expansion (`E21`–`E30`)

1. **Empirical Diagnostics & Cheatsheet Compression Loop:**
   - Run the disciplined **v0.4.0 → v0.4.1** A/B protocol on v0.5 features: freeze task prompts and hidden tests *before* tuning diagnostics, collect real multi-model failure histograms (non-thinking fast models + default-thinking models), add targeted `--ai-json` OOD hints for high-frequency hallucinations, and eliminate "syntax hesitation traps" in Section 1 to minimize both visible code tokens and hidden `<thought>` tokens.
2. **Single-Command `cai build`, `cai run` & `cai test` CLI (+ Optional Grammar Export):**
   - Extend `cai` to optionally invoke the discovered host C++20 compiler (`cl.exe`, `clang++`, or `g++`) directly into `build/.cai_cache/`:
     - `cai test file.cai [--ai-json]` — verify, transpile `--with-tests`, compile, and run embedded tests in one step.
     - `cai build app.cai -o app[.exe] [--ai-json]` — verify, transpile, and produce a native release binary, scrubbing any `extern` C++ compile diagnostics into `--ai-json`.
     - `cai run app.cai -- [args...]` — build and execute `fn main(args:[str])int`.
   - Evaluate `cai grammar [--gbnf | --lark]` to export CAI's formal CFG directly from the compiler version for optional fence-scoped constrained decoding (`XGrammar` / `llguidance`).
3. **Systems & Multi-Module Benchmark Suite (`E21`–`E30`):**
   - Keep `E01`–`E10` (`v0.3`) and `E11`–`E20` (`v0.4`) permanently frozen (`benchmarks/tests/frozen_v03.sha256` extended with frozen `v0.4` manifests).
   - Add **`E21`–`E30` (`--suite v05` / `v06`)** testing sum types + exhaustive `match`, `?` propagation, TCO loops, `{K:V}` maps with in-place accumulator fusion, `parse_int`/`parse_float`, bitwise protocol framing, and multi-file `import` libraries against C++20 and Typed Python.

---

## 4. Phase v1.0 — Graduation Milestone & 3-Tier Mini-Project Ladder

### v1.0 Release Gates
- Language specification and Section 1 cheatsheet frozen (`<= ~520` BPE tokens in `o200k_base` and `cl100k_base`).
- Multi-file `cai check --ai-json` latency `< 1.0 ms` on 10-module projects; `0` compiler warnings on generated C++20 under MSVC `/W4 /WX /permissive-` and GCC/Clang `-Wall -Wextra -Wpedantic -Werror`.
- Live LLM `Pass@3 >= 90%` and `0` `HIDDEN_TEST_FAIL` across `E01`–`E30` on reference frontier/flash models, with net negative Session Prompt-Cached tokens vs. C++20.

### Three-Tier Graduation Project Ladder

| Tier | Mini-Project(s) | Features Exercised | Why It Proves v1.0 Readiness |
| :--- | :--- | :--- | :--- |
| **Tier 1: CLI Classics** | 1. `hello.cai`<br>2. CLI Infix/RPN Expression Calculator<br>3. Streaming Word/Line/Byte Counter (`wc`) | `fn main(args:[str])int`, thin `extern` stdio/file shims, `parse_int`/`parse_float`, `Result`/`Option` + `?`, TCO tokenizer, `cai run` | Proves zero-ceremony CLI ergonomics, clean argv/exit-code handling, and safe untrusted-input parsing without exceptions or C++ boilerplate. |
| **Tier 2: Reusable Pure-CAI Library** | Multi-File **Structured Data & Log Query Engine** (`json.cai` / `csv.cai` + `query.cai` + `cli.cai`) | Multi-file `import`, sum types + exhaustive `match` (using container-indirect `[JsonVal]`/`{str:JsonVal}` if adopted in v0.5a, or a flat arena-indexed `[JsonNode]` table if strict DAG acyclicity is retained), `{str:V}` maps, TCO lexer/parser, NUL-safe `str` builtins, per-module `test` suites | Proves CAI can author, test, and compose non-trivial, dependency-free reusable libraries across module boundaries without header duplication or heap churn. |
| **Tier 3: Real-World Service Proof** | **Minimal HTTP/1.1 JSON Micro-Server** (~60-line auditable C++20 `extern "net_http.hpp"` POSIX/Winsock socket host + **100% pure CAI** HTTP/1.1 request parser, router, JSON validator, contracted handlers, and response serializer) | Thin `extern` I/O boundary, value structs/tuples/maps, `Result` + `?`, `req`/`ens` handler contracts, binary-safe byte `str`, stateless request isolation | Proves CAI can power real production-style web services and host pure-CAI libraries at native C++20 speed without GC pauses, `async`/`await` coloring, or framework bloat. |

---

## 5. Phase v1.1+ — Beyond General-Purpose: The AI-Native & RSI Frontier

> **Execution Guardrail:** All v1.1 work is strictly deferred until Phases v0.5, v0.6, and the v1.0 3-tier graduation ladder are complete and verified.

Once CAI v1.0 establishes a compact, complete, native-speed systems language for coding agents, **CAI v1.1** targets first-class compiler and verification primitives for **Recursive Self-Improvement (RSI)** and evolutionary code optimization loops (inspired by AlphaEvolve, Darwin Gödel Machine, STOP, and ADAS):
1. **Canonical AST/IR & Formatter Surface (`cai fmt`, `cai ast --ai-json`):** Zero-churn canonical formatting and span-addressed declaration replacement for evolutionary mutation and crossover.
2. **Automated Property Oracles & Static Purity Certification (`prop`, compiler-verified `pure` vs. `extern` boundary):** Bounded randomized/shrinking property tests combined with `req`/`ens` contracts to defeat reward hacking while guaranteeing safe in-process sandboxing for pure functions.
3. **Structured Fitness Telemetry (`bench` / `cai bench --ai-json`):** Machine-readable latency, heap-allocation count/bytes, and binary-size metrics emitted alongside correctness verdicts for Pareto-optimal evolutionary selection.
4. **Verifiable Self-Optimization Hooks:** Differential equivalence testing between unfused `-O0` codegen and fused/TCO passes so coding agents can safely evolve CAI's own C++20 optimizer passes.

See [`docs/RESEARCH_v1_1_AI_NATIVE.md`](RESEARCH_v1_1_AI_NATIVE.md) for the complete literature review, BPE/constrained-decoding analysis, Go/Rust gap matrix, and prioritized decision table.
