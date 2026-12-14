# CAI — AI-Native Programming Language & C++20 Transpiler

> **Vision:** Mainstream programming languages were designed for human typing ergonomics. **CAI** (`.cai`) is a statically typed, token-minimized programming language engineered specifically for **LLMs and coding agents**, implemented in dependency-free **C++20** as a sub-millisecond **verifier and loop-fusing transpiler to clean C++20**.

---

## Project Architecture & Value Proposition

CAI is not an isolated island runtime—it acts as an **AI-optimized frontend over C++20**:

1. **Compact, Low-OOD Syntax for LLMs:** The model writes concise `.cai` code using familiar 1-token keywords (`fn`, `let`, `if`, `then`, `else`, `int`, `float`, `bool`, `str`, `filter`, `map`, `sum`, `req`, `test`) and paren-free left-to-right pipelines (`xs | filter >0 | map *2 | sum`).
   - Targets **55–70% fewer BPE tokens than C++20** and **~20–35% fewer tokens than statically typed Python**, reaching near-untyped-Python compactness while preserving full static type safety.
2. **Sub-Millisecond Verification & Compact Agent Diagnostics:** `cai check --ai-json` validates syntax, types, scopes, and contracts in `< 1 ms` and emits single-line structured JSON errors with actionable hints instead of 50-line C++ template dumps—eliminating expensive multi-turn agent repair loops.
3. **Zero-Overhead Loop-Fused C++20 Output:** `cai cpp` transpiles chained pipelines (including `range(a, b)`) into a **single flat C++20 `for` loop** without intermediate `std::vector` allocations, preserving native C++20 speed, ecosystem interoperability, and human reviewability.

---

## The 4 Design Pillars of CAI

| Pillar | Bottleneck in Traditional Languages | The CAI Approach |
| :--- | :--- | :--- |
| **1. Real BPE Token Density** | Structural boilerplate (`{ }`, `;`, `return`, `#include`, closure headers) & rare abbreviations that split in BPE | Only high-frequency **1-token keywords** (`fn`, `let`, `int`, `float`, `str`, `bool`, `req`, `test`, `filter`, `map`, `sum`) already deeply embedded in LLM pre-training |
| **2. Autoregressive Pipelines (`\|`)** | Nested prefix calls `sum(map(filter(xs)))` force causal LLMs to plan inside-out and count closing parens | Strictly flat, paren-free left-to-right dataflow: `xs \| filter >0 \| map *2 \| sum` |
| **3. Inline 1-Line Verification** | Unit tests and preconditions live in separate files/frameworks or are skipped entirely | Co-located preconditions (`req`) and 1-line assertions (`test`) right next to the function |
| **4. AI-First JSON Feedback & Loop Fusion** | Verbose multi-line compiler diagnostics pollute agent context windows | Compact `< 1 ms` `--ai-json` diagnostics + automatic **pipeline loop fusion** to idiomatic C++20 |

---

## Repository Layout

```text
cai/
├── CMakeLists.txt          # Dependency-free C++20 build configuration (CMake + CTest)
├── README.md               # Project overview, architecture, and build instructions
├── SPEC.md                 # Complete CAI v0.1 specification & LLM system-prompt cheatsheet
├── examples/
│   └── first.cai           # Canonical CAI v0.1 example program
├── include/                # Compiler headers (.h)
│   ├── token.h             # Token kinds and source-location Token struct
│   ├── lexer.h             # Source text -> Token stream scanner
│   ├── diag.h              # Human & --ai-json diagnostic collector
│   ├── ast.h               # Typed AST node hierarchy
│   ├── parser.h            # Recursive-descent LL(1) parser (Tokens -> AST)
│   ├── sema.h              # Static type, scope, contract, and pipeline checker
│   └── codegen.h           # Loop-fusing C++20 code generator
├── src/                    # Compiler implementations (.cpp)
│   ├── lexer.cpp
│   ├── diag.cpp
│   ├── parser.cpp
│   ├── sema.cpp
│   ├── codegen.cpp
│   └── main.cpp            # CLI entry point (cai check / cai cpp)
├── tests/
│   └── test_main.cpp       # Unit & end-to-end tests across all compiler stages
└── benchmarks/             # Reproducible BPE token benchmark suite (tiktoken)
```

---

## Build & Test Commands

```powershell
# 1. Configure CMake build directory
cmake -S . -B build

# 2. Build compiler (cai) and test runner (cai_tests)
cmake --build build --config Release

# 3. Run unit & end-to-end test suite
ctest --test-dir build -C Release --output-on-failure
```

---

## MVP Roadmap

- [x] **Step 0:** Align repository, finalize English CAI v0.1 specification & LLM syntax cheatsheet (`SPEC.md`)
- [ ] **Step 1:** Implement `diag` (`--ai-json` & human output) and `lexer` (`token.h`, `lexer.h/.cpp`)
- [ ] **Step 2:** Implement `ast.h` and recursive-descent `parser` with paren-free pipeline desugaring
- [ ] **Step 3:** Implement static type, contract (`req`), and pipeline checker (`sema.h/.cpp`)
- [ ] **Step 4:** Implement loop-fusing C++20 transpiler (`codegen.h/.cpp`) and `cai` CLI
- [ ] **Step 5:** Build reproducible `tiktoken` benchmark suite (`o200k_base`, `cl100k_base`) vs. Python & C++20
