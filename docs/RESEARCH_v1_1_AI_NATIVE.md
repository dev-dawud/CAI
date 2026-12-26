# CAI Research Dossier: v0.6 LLM/Token Optimization, Go/Rust Gap Analysis & v1.1 AI-Native / RSI Primitives

**Baseline Context:** CAI v0.4.1 (`150be4a`) — 397-token Section 1 cheatsheet (`o200k_base` & `cl100k_base`), `< 0.4 ms` static verifier (`cai check --ai-json`), `-42.2%` to `-46.3%` static full-module BPE reduction vs. C++20, `9/10` `Pass@3` (`-40.8%` All-10 output, `-14.5%` net Session Prompt-Cached tokens) on `gemini-3.5-flash-lite`, and `0` `HIDDEN_TEST_FAIL` turns across all verified live `E11`–`E20` evaluations.

**Research Integrity Note:** Every academic paper, technical report, benchmark, and software engine cited in this dossier corresponds to real, publicly verifiable work (listed with authors, year, and canonical URL in [Section 5](#5-verified-references)). Established empirical results are explicitly distinguished from architectural extrapolations and open v1.1 hypotheses.

---

## 1. Recursive Self-Improvement (RSI) & Self-Optimizing Agent Loops — What Can Live Inside a Programming Language?

### 1.1 Empirical Literature Survey: From Proof-Gated Gödel Machines to Evolutionary Coding Agents

1. **Theoretical Proof-Gated Self-Modification — *Gödel Machines* (Schmidhuber, 2003, [arXiv:cs/0309048](https://arxiv.org/abs/cs/0309048)):**
   - *Established concept:* A self-referential system embeds its own source code and an explicit utility function, executing a self-rewrite only after formally proving that the new code yields higher expected utility.
   - *Practical bottleneck:* Automated formal proofs of global utility improvement over non-trivial, stateful programs remain computationally intractable. Even for narrow functional correctness specifications, *DafnyBench* (Loughridge et al., 2024, [arXiv:2406.08467](https://arxiv.org/abs/2406.08467)) demonstrates that requiring LLMs to synthesize full SMT proof annotations (`invariant`, `decreases`, auxiliary lemmas) introduces severe token overhead and proof-repair friction compared to generating executable code and contracts.

2. **Empirical Scaffolding & Meta-Agent Code Search — *STOP*, *ADAS*, *The AI Scientist*, *SICA*, and *Darwin Gödel Machine*:**
   - **STOP (*Self-Taught Optimizer*, Zelikman et al., 2023, [arXiv:2310.02304](https://arxiv.org/abs/2310.02304)):** Established that an LLM-driven seed "improver" program can recursively rewrite and improve its own code-generation scaffolding using empirical execution/utility feedback without updating model weights—while highlighting the need for sandboxing and anti-reward-hacking safeguards (e.g., preventing a mutator from disabling assertions).
   - **ADAS (*Automated Design of Agentic Systems*, Hu, Lu, & Clune, 2024, [arXiv:2408.08435](https://arxiv.org/abs/2408.08435)) & *The AI Scientist* (Lu et al., 2024, [arXiv:2408.06292](https://arxiv.org/abs/2408.06292)):** Demonstrated that representing agent workflows as Turing-complete code archives lets a meta-agent iteratively invent, test, and recombine superior agent architectures.
   - **SICA (*A Self-Improving Coding Agent*, Robeyns, Szummer, & Aitchison, 2025, [arXiv:2504.15228](https://arxiv.org/abs/2504.15228)):** Showed a self-referential coding agent directly editing its own repository (adding smarter file-editing, symbol-locator, and diff-verification tools) to improve SWE-bench Verified and LiveCodeBench scores across iterations.
   - **Darwin Gödel Machine (Zhang, Hu, Lu, Lange, & Clune, 2025, [arXiv:2505.22954](https://arxiv.org/abs/2505.22954)):** Replaced Schmidhuber's unprovable formal utility proofs with open-ended **Darwinian archive evolution + empirical benchmark evaluation**. Starting from a minimal coding agent, DGM autonomously evolved patch validation, context management, and peer-review loops, raising **SWE-bench from `20.0%` to `50.0%`** and **Aider Polyglot from `14.2%` to `30.7%`**.

3. **Evolutionary Algorithmic & Systems Optimization — *FunSearch* and *AlphaEvolve*:**
   - **FunSearch (Romera-Paredes et al., *Nature* 2024, [doi:10.1038/s41586-023-06924-6](https://doi.org/10.1038/s41586-023-06924-6)):** Paired an LLM mutating small priority/scoring functions with an automated deterministic evaluator and an island-model evolutionary database, discovering new extremal combinatorics constructions (cap set and bin-packing heuristics).
   - **AlphaEvolve (Novikov et al., Google DeepMind, 2025, [arXiv:2506.13131](https://arxiv.org/abs/2506.13131)):** Scaled evolutionary code search from single functions to multi-hundred-line modules and production systems using an ensemble of fast high-throughput models (*Gemini Flash*) and deep reasoning models (*Gemini Pro*) coupled to strict automated evaluators. AlphaEvolve improved $4 \times 4$ complex matrix multiplication to 48 scalar multiplications (first improvement over Strassen in 56 years) and optimized live Google datacenter scheduling, Verilog TPU arithmetic circuits, and Gemini training kernels.

### 1.2 Candid Boundary Analysis: Outer RSI Harness vs. Inner Language/Compiler Primitives

A programming language **should not** embed LLM HTTP clients, evolutionary island databases, or model-routing heuristics inside its runtime. Doing so couples a timeless compiler to ephemeral API schemas and violates CAI's dependency-free C++20 guarantee.

| Concern | Belongs In | Why |
| :--- | :---: | :--- |
| Population / archive selection (MAP-Elites, DGM tree, island pruning) | **Outer Harness** | Search policy varies by compute budget, problem horizon, and diversity metrics. |
| Model routing & prompt orchestration (Flash breadth vs. Pro depth) | **Outer Harness** | Endpoint capabilities, pricing, and reasoning modes evolve monthly. |
| OS-level resource quotas, container/job timeouts & network isolation | **Outer Harness** | Untrusted native binaries (`extern`) require OS process boundaries. |
| **Sub-millisecond syntactic, type & contract rejection (`< 0.4 ms`)** | **CAI Compiler** | Evolutionary loops generate thousands of broken mutations; discarding 80–95% of invalid candidates in `0.3 ms` instead of `500–3,000 ms` C++ invocations speeds pre-filtering by **`1,000x`**. |
| **Behavioral soundness & anti-reward-hacking contracts (`req`/`ens`)** | **CAI Language** | Separating immutable spec contracts/tests from mutable implementation bodies stops evolved candidates from silently weakening checks. |
| **Static purity / capability certification (`pure` vs. `extern`)** | **CAI Compiler** | Pure CAI expressions cannot touch files, sockets, globals, or clocks unless reaching an `extern` declaration—giving the compiler a sound static sandbox certificate. |
| **Canonical formatting & span/declaration AST patching** | **CAI Compiler** | Eliminates whitespace/style noise in evolutionary archives and enables surgery on exact declarations without regex/diff corruption. |
| **Deterministic multi-metric fitness telemetry (time, allocs, bytes)** | **CAI Compiler** | Built-in generated C++20 measurement harnesses give AlphaEvolve-style Pareto evaluators noise-minimized native fitness vectors out of the box. |

### 1.3 Concrete Evaluation of Candidate CAI v1.1 RSI Primitives

1. **Canonical Formatter & Machine-Readable AST/Patch Hooks (`cai fmt`, `cai ast --ai-json`, `--replace-fn`):**
   - *Empirical grounding:* Wu, Anderson, & Guha ([arXiv:2607.22807](https://arxiv.org/abs/2607.22807)) show coding agents waste substantial tokens on cosmetic refactoring after solving a task; AlphaEvolve ([arXiv:2506.13131](https://arxiv.org/abs/2506.13131)) relies on targeted `EVOLVE-BLOCK` diff markers to mutate hot functions within larger files.
   - *CAI v1.1 design:* Because CAI is expression-only with 1-way syntax, a deterministic canonical formatter (`cai fmt`) has **0 configuration flags** and maps semantically identical ASTs to a single canonical token sequence (deduplicating evolutionary archives). Adding `cai replace <file.cai> --fn <name> --from <patch.cai> --ai-json` lets an evolutionary mutator replace a single function body while guaranteeing that `type` definitions, `req`/`ens` signatures, and `test` oracles remain **immutable and tamper-proof** (preventing STOP/DGM-style reward hacking!).

2. **Executable Specifications, Property Oracles (`prop`) & Static Purity Certification:**
   - *Empirical grounding:* Fixed unit tests in evolutionary loops are vulnerable to lookup-table overfitting (e.g., `gemini-3.5-flash-lite` unrolling a 41-branch float lookup table on `E16_reading` in v0.4.0!). Conversely, full theorem proving (*DafnyBench*, [arXiv:2406.08467](https://arxiv.org/abs/2406.08467)) is too token-expensive for inner-loop evolution.
   - *CAI v1.1 design (Hypothesis — High Confidence):* Introduce lightweight bounded property declarations (`prop sort_idempotent(xs:[int]) = sort(sort(xs)) == sort(xs)`), compiled into deterministic seeded PRNG + boundary-value C++20 fuzzers (reusing the exact boundary/seeded vector architecture proven in `benchmarks/domain_cases.py`, plus minimal counterexample shrinking emitted as single-line JSON). Pair this with compiler-reported `"pure": true|false` per function in `--ast-json`: any function whose transitive call graph contains zero `extern` declarations is guaranteed **referentially transparent and side-effect-free** (modulo out-of-range/contract exceptions and TCO non-termination, bounded by step/time budgets).

3. **Built-In Micro-Benchmarking & Multi-Objective Fitness Oracles (`bench` / `cai bench --ai-json`):**
   - *Empirical grounding:* AlphaEvolve ([arXiv:2506.13131](https://arxiv.org/abs/2506.13131)) optimizes multi-objective fitness vectors (correctness + latency/ops/area). Writing reliable C++ micro-benchmarks manually requires `DoNotOptimize` barriers, warmup loops, and allocation counters.
   - *CAI v1.1 design:* Add top-level `bench` declarations (e.g., `bench paid_total(sample_lines())`) that `cai bench file.cai --ai-json` compiles in Release (`-O2` / `/O2`) with compiler dead-code barriers and a lightweight global `operator new` counter, outputting one JSON line: `{"ok":true,"tests_passed":12,"props_passed":4,"benches":[{"name":"paid_total","ns_median":142.5,"allocs":0,"alloc_bytes":0}],"bin_bytes":18432}`. Notice how `allocs: 0` directly rewards loop-fused and in-place TCO/fold mutations!

4. **Verifiable Self-Optimization Hooks (Evolving CAI's Own Transpiler Passes):**
   - *Hypothesis / Speculative v1.1+ Frontier:* Keep CAI's C++20 codegen split between a dead-simple unfused reference emitter (`--opt=none`) and loop-fusing/TCO/move-eliding passes (`--opt=fuse`). An outer DGM/AlphaEvolve agent can mutate `src/codegen.cpp` fusion heuristics and validate every candidate commit against: (a) 0-warning `/W4 /WX` build, (b) `ctest` 100%, (c) differential equivalence (`--opt=none` vs. `--opt=fuse` across 10,000+ `prop` cases), and (d) net `cai bench --ai-json` speedup + `allocs` reduction across `corpus` + `corpus_v04` + `corpus_v05`.

---

## 2. Pushing BPE Token Efficiency & Zero-Shot LLM Accuracy Further (Actionable Inputs for v0.6 & v1.1)

### 2.1 What the Literature & CAI's Own Traces Reveal

1. **Language Verbosity, Compile Churn & Agent Workarounds:**
   - **Tokenmaxxing (Wu, Anderson, & Guha, 2026, [arXiv:2607.22807](https://arxiv.org/abs/2607.22807)):** Controlled cross-language evaluations show coding-agent token bills vary dramatically across languages. Strict, verbose, or unfamiliar type systems (Rust, Java, OCaml) trigger multi-turn compile-fix churn, Python-in-comments prototyping, and post-solution cosmetic rewrites.
   - **Token Sugar (Sun et al., 2025, [arXiv:2512.08266](https://arxiv.org/abs/2512.08266)):** Compressing recurring verbose AST patterns into reversible token-efficient shorthands achieves a **12.9–15.1% static Python token reduction** and **up to 11.2% LLM generation token savings** without hurting `Pass@1`—validating CAI's core thesis of fusing filter/map/fold/contract boilerplate into dense 1-way expressions (`-42.2%` to `-49.6%` fewer static `o200k_base` tokens than C++20).

2. **Why Novel Syntax Inflates Hidden `<thought>` Tokens — And How v0.4.1 Proved the Fix:**
   - **Empirical literature:** *MultiPL-E* (Cassano et al., 2022, [arXiv:2208.08227](https://arxiv.org/abs/2208.08227)) documents the distribution gap on low-frequency languages, while Chen et al. (*Do NOT Think That Much for 2+3=?*, 2024, [arXiv:2412.21187](https://arxiv.org/abs/2412.21187)) show reasoning models suffer severe token inflation ("overthinking") when uncertain about constraints or verification rules, repeatedly simulating alternatives inside `<thought>`.
   - **CAI's empirical confirmation (`v0.4.0` vs. `v0.4.1`):**
     - On `gemma-4-31b-it` (`v0.4.0`), matched CAI pure code was **`-51.1%` smaller** than C++20 (`775` vs. `1,585` tokens), yet hidden `<thought>` tokens were **`+38.5%` higher** (`15,320` vs. `11,060`). Inspecting the traces showed the model debating *unspecified* boundary behaviors (`to_str` float formatting, whether `str` truncates on `\0`, whether `split`/`join` are pipe stages, and whether `result` or `_` binds in `ens`).
     - In `v0.4.1`, **without adding a single BPE token to the 397-token cheatsheet**, making those exact semantics explicit (`(_=return)`, `NUL-safe byte s[i]`, `to_str(x) (3.0->"3", -0.0->"0", lowercase bool)`) plus targeted point-free/keyword OOD hints eliminated `result`-in-`ens` errors to **`0/20`**, dropped `gemini-3.5-flash-lite` `E16_reading` output by **`-88.9%`** (`847 -> 94` tokens), cut All-10 output to **`-40.8%` vs. C++20**, and raised `Pass@3` from **`60%` to `90%`**.
   - **Design Law for v0.5/v0.6:** *Every underspecified semantic edge in the cheatsheet is paid for 10x–50x over in hidden reasoning tokens or defensive lookup-table code.*

3. **Grammar-Constrained Decoding (GCD) — High-Speed Engines vs. The Reasoning Alignment Trap:**
   - **Established speedup:** Modern engines—*Outlines* (Willard & Louf, 2023, [arXiv:2307.09702](https://arxiv.org/abs/2307.09702)), *SynCode* (Ugare et al., 2024, [arXiv:2403.01632](https://arxiv.org/abs/2403.01632)), *XGrammar* (Dong et al., 2024, [arXiv:2411.15100](https://arxiv.org/abs/2411.15100)), and *llguidance* ([github.com/guidance-ai/llguidance](https://github.com/guidance-ai/llguidance))—precompute DFA/pushdown token masks so CFG enforcement adds near-zero latency per token on local/open-weight servers (`vLLM`, `SGLang`, `llama.cpp`).
   - **Critical caveat (Established Empirical Warning):**
     - Tam et al. (*Let Me Speak Freely?*, 2024, [arXiv:2408.02442](https://arxiv.org/abs/2408.02442)) prove that forcing strict format/grammar constraints from token 1 significantly degrades multi-step LLM reasoning accuracy.
     - Biagiola et al. (*The Alignment Problem in Constrained Code Generation*, 2026, [arXiv:2606.21619](https://arxiv.org/abs/2606.21619)) show that overly rigid or incomplete type-level constrainers distort token probability distributions and frequently **underperform unconstrained decoding** in functional correctness!
   - **Actionable Synthesis for CAI v0.6 ("Free-Think, Grammar-Fence, Fast-Verify"):**
     1. **Never** constrain `<thought>` tokens or attempt type-sensitive logit masking during decoding.
     2. Export CAI's exact, sound context-free EBNF/GBNF/Lark grammar (`cai grammar --gbnf` / `--lark`) for **fence-triggered structural decoding** (e.g., XGrammar / llguidance *TagDispatch* activating CFG masking **only** between ```` ```cai ```` and ```` ``` ````), which eliminates surface `E_LEX` / `E_SYNTAX` mistakes (like `fn(x:int)` lambdas, `let ... in`, or trailing `;`) on local/open-weight servers without impairing reasoning.
     3. Rely on CAI's `0.3 ms` `cai check --ai-json` for context-sensitive type, arity, exhaustiveness, and contract repair on hosted APIs where logit masks are unavailable.

### 2.2 Concrete v0.5 / v0.6 BPE & Prompt-Engineering Rules

1. **Single-Token BPE Keyword Audit (`o200k_base` & `cl100k_base`):**
   - Prefer single-token ASCII keywords and constructors that align cleanly with standard BPE merges: `match`, `import`, `Option`, `Result`, `Some`, `None`, `Ok`, `Err`, `find`, `zip`, `get`, `put`, `has`, `del`, `keys` are **1 BPE token each** in `o200k_base` and `cl100k_base`. Avoid multi-token compound camelCase/snake_case keywords when a crisp 1-token word exists.
2. **Pre-Empt Top Cross-Language Priors Directly in Section 1 & OOD Hints:**
   - Notice `gemini-3.5-flash-lite`'s *only* remaining v0.4.1 failure (`E11_paid_total`) came from inventing `forall(xs, ...)` in `req` instead of `xs | all ...`. In v0.6, adding a 1-line OOD hint in `SemanticAnalyzer::check_call` for unknown `forall`/`all`/`any`/`exists` (`"use pipeline 'xs | all <pred>' or 'xs | any <pred>' instead of 'forall(...)'"`) directly turns that 3-turn failure into a 1-turn repair at **0 cheatsheet BPE cost**!
   - Similarly, on `gemma-4-31b-it` `E12_departures` (`xs | fold((0, false)) (...).0`), detecting postfix `.0`/`.field` attached directly to a `fold` body when the `fold` accumulator is a tuple/struct can emit a targeted hint: `"wrap the pipeline in parentheses before projecting: '(xs | fold(init) body).0'"`.
3. **Concrete Fix Templates in `--ai-json` `hint`:**
   - Every `--ai-json` `hint` should include the substituted identifier/expression skeleton (e.g., `"call 'format_meter(_)' with the pipeline element '_'"` rather than `"point-free calls are disallowed"`), minimizing repair-turn thinking tokens.

---

## 3. Minimalist Gap Analysis vs. Go & Rust (Web Servers, Libraries & LLM Ergonomics Without Bloat)

### 3.1 Why Go and Rust Perform Strongly for Coding Agents — And Where Each Costs Tokens

Cross-language agent benchmarks—including *Multi-SWE-bench* (Zan et al., 2025, [arXiv:2504.02605](https://arxiv.org/abs/2504.02605)), *CRUST-Bench* (Khatry et al., 2025, [arXiv:2504.15254](https://arxiv.org/abs/2504.15254)), *Tokenmaxxing* (Wu et al., 2026, [arXiv:2607.22807](https://arxiv.org/abs/2607.22807)), and the *Aider Polyglot* benchmark—highlight a sharp trade-off between **Go** and **Rust**:

- **Why Go succeeds for agents:** Small orthogonal specification (25 keywords, 1 loop construct, `gofmt` canonical style), sub-second compilation, zero header files, explicit value/error flow, and a uniform `net/http` (`HandlerFunc(ResponseWriter, *Request)`) standard interface. **Where Go leaks tokens & bugs:** `if err != nil { return ..., err }` adds 15–25 BPE tokens per fallible call; `nil` pointers and zero-initialized structs bypass compile-time totality; non-exhaustive `switch` and shared-memory goroutine data races escape to runtime.
- **Why Rust succeeds for agents:** Algebraic data types (`Option<T>`, `Result<T, E>`), exhaustive `match`, 1-token `?` error propagation, value-oriented data modeling, Cargo/module hygiene, and structured `rustc` diagnostics with concrete code-fix suggestions. **Where Rust burns agent budgets:** Borrow-checker lifetime annotations (`'a`), `&str` vs. `String` / `Pin` / `Arc<Mutex<T>>` ownership friction (documented in *CRUST-Bench* [arXiv:2504.15254](https://arxiv.org/abs/2504.15254) and *Tokenmaxxing* [arXiv:2607.22807](https://arxiv.org/abs/2607.22807)), multi-second `cargo check`/`rustc` turnaround, and opaque trait/proc-macro/`async` error cascades.

**CAI's Sweet Spot:** Combine **Go's tiny 1-way grammar and headerless compilation speed** (`< 1 ms` static check!) with **Rust's algebraic `Option`/`Result`, exhaustive `match`, `?` propagation, and `req`/`ens` contracts**—while **completely avoiding Rust's borrow checker** through immutable value semantics backed by compiler-generated C++20 `const T&` parameter passing, RVO, and rvalue-move accumulator optimizations!

### 3.2 Workload Gap Matrix: CAI v0.4.1 vs. Go vs. Rust

| Capability Needed | Go | Rust | CAI v0.4.1 Today | Minimal CAI v0.5 / v0.6 Addition |
| :--- | :--- | :--- | :--- | :--- |
| **(a) Reusable Libraries: Multi-file modularity** | Package dir (`import`) | `mod` / `use` / Cargo | Single `.cai` file + C++ `extern` | **v0.5c:** Headerless `import "path/mod.cai"` (DAG, unity C++20 emit) |
| **(a) Typed fallible errors without exceptions** | `(T, error)` + `if err != nil` *(verbose)* | `Result<T, E>` + `?` *(1 token)* | Runtime `req` throws (`invalid_argument`) | **v0.5a:** `Option[T]`, `Result[T, E]`, exhaustive `match`, postfix `?`, `parse_int`/`parse_float` |
| **(a) Key-value lookup & indexing** | `map[K]V` *(mutable, non-deterministic order)* | `HashMap` / `BTreeMap` | Linear `[T]` / struct lists only | **v0.5b:** `{K:V}` value maps (`std::map<K, V>`, deterministic `==`, in-place fold move) |
| **(a) Unbounded parsers & state machines** | `for` loop | `loop` / `while` / iterators | Bounded `a..b` / `[T]` pipes or stack recursion | **v0.5a:** Automatic C++20 Tail-Call Optimization (TCO -> `while (true)`) |
| **(b) Web Servers: Binary/NUL-safe byte buffers** | `[]byte` / `string` | `&[u8]` / `Vec<u8>` | **Already supported** (NUL-safe byte `str` + `sub`/`split`) | **v0.5b:** Bitwise builtins (`bit_and`, `shl`, `shr`) + byte/ASCII code helpers (`byte_at` / `from_byte`) |
| **(b) HTTP routing, headers & JSON payloads** | `net/http` + `encoding/json` | `axum`/`hyper` + `serde` | Manual `str` parsing only | **v1.0 Tier 2/3:** Pure-CAI `json.cai` & `http.cai` libraries over sum types + `{str:str}` maps |
| **(b) Concurrency & socket event loop** | Goroutines + netpoller | `tokio` + `async`/`await` + `Send`/`Sync` | None (single-call pure C++ functions) | **Host-Delegated Stateless Handler Model:** Thin C++20 `extern` accept/thread-pool invokes pure-value CAI `fn handle(req:HttpReq)HttpResp` |

### 3.3 The "Stateless CAI Handler over Native C++20 Host" Service Architecture

To run real HTTP/RPC microservices without bloating CAI into a 2,000-token `async`/goroutine runtime:
1. **Transport stays in an auditable ~60–100 line C++20 `extern` host header** (POSIX sockets / Winsock / `epoll` / thread pool—or embedding into an existing C++20 service binary).
2. **Protocol parsing, routing, validation, contracts, and business logic live 100% in CAI** (`fn handle(req:HttpReq)HttpResp` or `fn step(state:AppState, req:HttpReq)(AppState, HttpResp)`).
3. Because CAI values are immutable and have **zero shared mutable globals**, the C++20 host can execute `handle(req)` concurrently across `N` worker threads with **zero data races, zero mutexes, zero GC pauses, and zero `async`/`await` function coloring**.

### 3.4 Features CAI Must Explicitly Reject (Anti-Bloat Guardrails)

| Feature from Go / Rust / C++ | Why CAI Explicitly Rejects It |
| :--- | :--- |
| **Lifetime annotations & borrow checking (`&'a mut T`)** | Single largest source of multi-turn compile churn for LLMs in Rust ([arXiv:2504.15254](https://arxiv.org/abs/2504.15254), [arXiv:2607.22807](https://arxiv.org/abs/2607.22807)); CAI achieves memory safety via acyclic value types + C++20 `const&`/RVO/in-place temporary moves. |
| **OOP classes, methods (`x.foo()`), inheritance, `trait`/`interface` hierarchies** | Violates 1-way call syntax (`foo(x)` vs `x.foo()`); sum types + exhaustive `match` + top-level `fn` cover data polymorphism cleanly. |
| **`null` / `nil` & implicit zero-value structs** | Eliminated by positional construction and explicit `Option[T]` + exhaustive `match`. |
| **C/C++ header/source split (`.h` / `.cpp`)** | Doubles token count and causes signature-drift bugs; CAI `import` resolves `.cai` files directly. |
| **`async` / `await`, goroutines, channels & mutexes inside CAI** | Bifurcates the function ecosystem ("colored functions") and invites deadlocks/races; C++20 `extern` hosts manage I/O concurrency outside pure CAI handlers. |
| **Imperative loops (`for`, `while`, `break`, `continue`) & mutable assignment** | Duplicates pipelines (`filter`/`map`/`fold`) + TCO tail recursion and destroys referential transparency needed for v1.1 static purity certification. |
| **Macros / `comptime` / template metaprogramming** | Produces opaque diagnostics and explodes grammar complexity for constrained decoding and LLM reasoning. |
| **User-level `try` / `catch` exception handling** | `req`/`ens` remain invariant assertion boundaries (`invalid_argument` / `logic_error`), while expected domain errors use typed `Result[T, E]` + `?`. |

---

## 4. Prioritized Decision Matrix (Direct Action Map)

| Candidate Feature / Primitive | Target Phase | Est. Cheatsheet BPE Cost | Impact: Token Efficiency | Impact: Zero-Shot & `Pass@3` | Impact: RSI Readiness | Key Risk / Trade-off & Mitigation |
| :--- | :---: | :---: | :--- | :--- | :--- | :--- |
| **Automatic C++20 Tail-Call Optimization (TCO)** | **v0.5a** | **0 tokens** | **High** (compact recursive loops) | **High** (natural functional recursion never stack-overflows) | **High** (unbounded state machines while preserving purity) | Must use temporary variables when reassigning mutually dependent tail-call parameters. |
| **Sum Types (`A(T) \| B`), `Option[T]`, `Result[T, E]` & Exhaustive `match`** | **v0.5a** | **Medium (~35–40 tok)** | **High** (replaces sentinel tuples/booleans) | **High** (compiler exhaustiveness catches missed cases in `< 0.5 ms`) | **High** (total functions, zero `null` crashes) | Disambiguate top-level `type T = A \| B` variant `\|` cleanly from expression pipeline `\|` (disjoint grammar contexts). |
| **Postfix `?` Error Propagation (`Option` / `Result`)** | **v0.5a** | **Low (~8–10 tok)** | **Very High** (1 token vs. 4-line `match` / Go `if err != nil`) | **High** (familiar from Rust, prevents nested `match` drift) | **Medium** | Restrict strictly to `Option`->`Option` and `Result[T, E]`->`Result[U, E]` with matching error type `E`. |
| **Fallible `parse_int` / `parse_float` (+ `byte_at` / `from_byte`)** | **v0.5a/b** | **Low (~8–10 tok)** | **Medium** (eliminates custom char-loop parsers) | **High** (locale-independent `std::from_chars`, no `extern` guesswork) | **Medium** | Specify strict full-string match (no trailing characters, no `NaN`/`Inf`). |
| **Immutable / Move-Optimized Value Maps `{K:V}`** | **v0.5b** | **Medium (~20–25 tok)** | **High** (replaces $O(N^2)$ association-list scans) | **High** (`get` returning `Option[V]` composes with `match`/`?`) | **Medium** | Lower to `std::map<K, V>` for deterministic `==`/`keys(m)` and optimize rvalue `put(acc, k, v)` in `fold` to mutate in-place. |
| **Curated Pipeline Extensions (`find P`, `zip`, `sort_by E`)** | **v0.5b** | **Low (~10–15 tok)** | **Medium-High** (eliminates boilerplate helpers) | **Medium** (must keep stage vs. builtin distinction crystal clear) | **Low** | Keep `zip(xs, ys)` a function builtin (like `split`/`join`) and emit targeted OOD hints if piped as `\| zip`. |
| **Bitwise Builtins (`bit_and`, `bit_or`, `bit_xor`, `bit_not`, `shl`, `shr`)** | **v0.5b** | **Low (~10 tok)** | **Low-Medium** (essential for binary protocols/hashes) | **High** (avoids `\|` pipe collision and operator-precedence bugs) | **Low** | Enforce `0 <= shift < 64` to prevent C++ undefined shift behavior. |
| **Headerless Multi-File `import` + `fn main(args:[str])int`** | **v0.5c** | **Low-Med (~20–25 tok)** | **Very High** (zero `.h`/`.cpp` duplication across modules) | **High** (1-way relative file imports, cycle diagnostics) | **High** (modular library evolution) | Keep `cai cpp --with-tests` running `test` blocks even when `fn main` is present. |
| **Targeted OOD Hints (`forall` -> `\| all`, `(xs \| fold...).0`)** | **v0.6** | **0 tokens** | **High** (cuts wasted retry turns) | **Very High** (directly addresses remaining v0.4.1 `E11`/`E12` misses) | **Medium** | Validate via strict frozen-task A/B ablation (`E21`–`E30`). |
| **Single-Command `cai test` / `cai build` / `cai run`** | **v0.6** | **0 tokens** | **Medium** (fewer agent shell turns) | **High** (auto-discovers MSVC/Clang/GCC & scrubs `extern` errors) | **High** (1-call inner evaluation loop) | Cache toolchain discovery (`vcvars64`) so build invocations stay fast. |
| **Formal Grammar Export (`cai grammar --gbnf` / `--lark`)** | **v0.6** | **0 tokens** | **Medium** (prevents `E_LEX`/`E_SYNTAX` retries) | **Medium-High** *only when fence-scoped* (TagDispatch) | **Medium** | Never constrain `<thought>` tokens ([arXiv:2408.02442](https://arxiv.org/abs/2408.02442), [arXiv:2606.21619](https://arxiv.org/abs/2606.21619)); keep optional. |
| **Canonical Formatter & Safe Function Patching (`cai fmt`, `--replace-fn`)** | **v1.1** | **0 tokens** | **High** (stops cosmetic diff churn) | **Medium** | **Very High** (archive deduplication + tamper-proof contract/test boundaries) | Defer until v1.0 grammar is frozen. |
| **Bounded Property Oracles (`prop`) & Static Purity Flag (`"pure": true`)** | **v1.1** | **Low (~10 tok in v1.1)** | **Medium** (1-line universal specs vs. 20 unit tests) | **Medium** (shrunk JSON counterexamples accelerate repair) | **Very High** (defeats evolutionary reward hacking & certifies sandbox safety) | Bound PRNG sample counts and TCO step budgets so fuzzing stays `< 50 ms`. |
| **Built-In Micro-Benchmarking (`bench` / `cai bench --ai-json`)** | **v1.1** | **Low (~8 tok in v1.1)** | **Low** | **Low** | **Very High** (native latency + heap-alloc + binary-size Pareto fitness vector) | Pin warmup/iteration budgets and report exact `allocs` (deterministic!) alongside median `ns`. |
| **Differential Codegen Verifier (`--opt=none` vs. `--opt=fuse`)** | **v1.1** | **0 tokens** | **Low** | **Low** | **High** (enables safe AI self-improvement of CAI's C++20 optimizer passes) | Maintain a minimal ~300-line unfused reference backend for ground-truth equivalence. |
| **Borrow Checker / Lifetimes, OOP Methods, `async`/`await`, Macros, `while`/`for`** | **Explicitly Rejected** | **Saved 150–400+ tok** | **Preserves -40%+ advantage** | **Prevents multi-turn borrow/coloring/precedence churn** | **Preserves purity & 1-way AST canonicality** | Delegate socket event loops & concurrency to thin C++20 `extern` hosts. |

---

## 5. Verified References

1. **Schmidhuber, J. (2003).** *Gödel Machines: Self-Referential Universal Problem Solvers Making Provably Optimal Self-Improvements.* [https://arxiv.org/abs/cs/0309048](https://arxiv.org/abs/cs/0309048)
2. **Zelikman, E., Lorch, E., Mackey, L., & Kalai, A. T. (2023).** *Self-Taught Optimizer (STOP): Recursively Self-Improving Code Generation.* [https://arxiv.org/abs/2310.02304](https://arxiv.org/abs/2310.02304)
3. **Romera-Paredes, B., Barekatain, M., Novikov, A., Balog, M., Kumar, M. P., Dupont, E., Ruiz, F. J. R., Ellenberg, J. S., Wang, P., Fawzi, O., Kohli, P., & Fawzi, A. (2024).** *Mathematical discoveries from program search with large language models (FunSearch).* *Nature*, 625, 468–475. [https://doi.org/10.1038/s41586-023-06924-6](https://doi.org/10.1038/s41586-023-06924-6)
4. **Lu, C., Lu, C., Lange, R. T., Foerster, J., Clune, J., & Ha, D. (2024).** *The AI Scientist: Towards Fully Automated Open-Ended Scientific Discovery.* [https://arxiv.org/abs/2408.06292](https://arxiv.org/abs/2408.06292)
5. **Hu, S., Lu, C., & Clune, J. (2024).** *Automated Design of Agentic Systems (ADAS).* [https://arxiv.org/abs/2408.08435](https://arxiv.org/abs/2408.08435)
6. **Loughridge, C., Sun, Q., Ahrenbach, S., Cassano, F., Sun, C., Sheng, Y., Mudide, A., Misu, M. R. H., Amin, N., & Tegmark, M. (2024).** *DafnyBench: A Benchmark for Formal Software Verification.* [https://arxiv.org/abs/2406.08467](https://arxiv.org/abs/2406.08467)
7. **Robeyns, M., Szummer, M., & Aitchison, L. (2025).** *A Self-Improving Coding Agent (SICA).* [https://arxiv.org/abs/2504.15228](https://arxiv.org/abs/2504.15228)
8. **Zhang, J., Hu, S., Lu, C., Lange, R., & Clune, J. (2025).** *Darwin Gödel Machine: Open-Ended Evolution of Self-Improving Agents.* [https://arxiv.org/abs/2505.22954](https://arxiv.org/abs/2505.22954)
9. **Novikov, A., Vũ, N., Eisenberger, M., Dupont, E., Huang, P.-S., Wagner, A. Z., Shirobokov, S., Kozlovskii, B., Ruiz, F. J. R., Mehrabian, A., Kumar, M. P., See, A., Chaudhuri, S., Holland, G., Davies, A., Nowozin, S., Kohli, P., & Balog, M. (2025).** *AlphaEvolve: A coding agent for scientific and algorithmic discovery.* [https://arxiv.org/abs/2506.13131](https://arxiv.org/abs/2506.13131)
10. **Cassano, F., Gouwar, J., Nguyen, D., Nguyen, S., Phipps-Costin, L., Pinckney, D., Yee, M.-H., Zi, Y., Anderson, C. J., Feldman, M. Q., Guha, A., Greenberg, M., & Jangda, A. (2022).** *MultiPL-E: A Scalable and Extensible Approach to Benchmarking Neural Code Generation.* [https://arxiv.org/abs/2208.08227](https://arxiv.org/abs/2208.08227)
11. **Willard, B. T., & Louf, R. (2023).** *Efficient Guided Generation for Large Language Models (Outlines).* [https://arxiv.org/abs/2307.09702](https://arxiv.org/abs/2307.09702)
12. **Ugare, S., Suresh, T., Kang, H., Misailovic, S., & Singh, G. (2024).** *SynCode: LLM Generation with Grammar Augmentation.* [https://arxiv.org/abs/2403.01632](https://arxiv.org/abs/2403.01632)
13. **Tam, Z. R., Wu, C.-K., Tsai, Y.-L., Lin, C.-Y., Lee, H.-y., & Chen, Y.-N. (2024).** *Let Me Speak Freely? A Study on the Impact of Format Restrictions on Performance of Large Language Models.* [https://arxiv.org/abs/2408.02442](https://arxiv.org/abs/2408.02442)
14. **Dong, Y., Ruan, C. F., Cai, Y., Lai, R., Xu, Z., Zhao, Y., & Chen, T. (2024).** *XGrammar: Flexible and Efficient Structured Generation Engine for Large Language Models.* [https://arxiv.org/abs/2411.15100](https://arxiv.org/abs/2411.15100)
15. **Guidance AI (2024–2025).** *llguidance: Super-fast Structured Outputs for LLMs.* [https://github.com/guidance-ai/llguidance](https://github.com/guidance-ai/llguidance)
16. **Chen, X., Xu, J., Liang, T., He, Z., Pang, J., Yu, D., Song, L., Liu, Q., Zhou, M., Zhang, Z., Wang, R., Tu, Z., Mi, H., & Yu, D. (2024).** *Do NOT Think That Much for 2+3=? On the Overthinking of o1-Like LLMs.* [https://arxiv.org/abs/2412.21187](https://arxiv.org/abs/2412.21187)
17. **Zan, D., Huang, Z., Liu, W., Chen, H., Zhang, L., Xin, S., Chen, L., Liu, Q., Zhong, X., Li, A., Liu, S., Xiao, Y., Chen, L., Zhang, Y., Su, J., Liu, T., Long, R., Shen, K., & Xiang, L. (2025).** *Multi-SWE-bench: A Multilingual Benchmark for Issue Resolving.* [https://arxiv.org/abs/2504.02605](https://arxiv.org/abs/2504.02605)
18. **Khatry, A., Zhang, R., Pan, J., Wang, Z., Chen, Q., Durrett, G., & Dillig, I. (2025).** *CRUST-Bench: A Comprehensive Benchmark for C-to-safe-Rust Transpilation.* [https://arxiv.org/abs/2504.15254](https://arxiv.org/abs/2504.15254)
19. **Sun, Z., Yang, C.-R., Shi, Y., Xie, C., Gu, X., & Lo, D. (2025).** *Token Sugar: Making Source Code Sweeter for LLMs through Token-Efficient Shorthand.* [https://arxiv.org/abs/2512.08266](https://arxiv.org/abs/2512.08266)
20. **Biagiola, M., Cesario, J. G., Di Grazia, L., Zakhour, G., & Salvaneschi, G. (2026).** *The Alignment Problem in Constrained Code Generation.* [https://arxiv.org/abs/2606.21619](https://arxiv.org/abs/2606.21619)
21. **Wu, Z., Anderson, C. J., & Guha, A. (2026).** *The Best Programming Language for Tokenmaxxing: An Investigation of Coding Agent Behavior Across Programming Languages.* [https://arxiv.org/abs/2607.22807](https://arxiv.org/abs/2607.22807)
