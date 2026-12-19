---
name: cai
description: Write, verify, and transpile statically typed CAI v0.2 (.cai) modules to loop-fused C++20 using sub-millisecond --ai-json compiler diagnostics.
---

# CAI v0.2 Agent Skill

Use this skill whenever writing, editing, verifying, or transpiling `.cai` source files. **CAI v0.2** is a statically typed, expression-oriented frontend language that transpiles with zero external dependencies into clean, loop-fused **C++20**.

---

## 1. Canonical CAI v0.2 Surface Syntax Cheatsheet

```text
CAI v0.2 syntax (// comment; no {}/return, no lambdas, no trailing ';'):
Types: int, float, bool, str, [T]
Ops: + - * / % == != < <= > >= && || !
Fn: fn sq(x:int)int = x * x
  fn f(a:int)int req a > 0 = expr (optional req <bool>, not pattern-match)
Let: let x = e1; e2
If: if c then a else b
Range & len: a..b, len(x)
Pipes (on [T], a..b, str; _ = elem; op rhs = _ op rhs):
  xs | filter >0 | map *2 | sum
  1..n+1 | filter _ % 2 == 0 | map if _ > 0 then _ else 0 | sum
  s | filter == "a" | count
  Stages: filter P, map E, any P, all P, sum, count, min, max (map -1 is _-1; negate: (-_))
Tests: test f: a, b => r1; c, d => r2 (or test expr)
```

---

## 2. 3-Step Sub-Millisecond Verification & Transpilation Workflow

Always verify generated `.cai` code through the `cai` CLI before considering a task complete:

1. **Check (`< 1 ms`, structured JSON):**
   ```bash
   cai check <file>.cai --ai-json
   ```
   - Success returns `{"ok":true,"ms":0.071}` (exit code `0`).
   - Failure returns up to 5 actionable diagnostics (`{"ok":false,"ms":...,"err":[{"code":"...","line":...,"col":...,"got":"...","want":"...","hint":"..."}]}` with `"omitted": N` if more than 5 errors exist).
2. **Repair:**
   - Apply the `"hint"` at each reported `line`/`col` and re-run `cai check <file>.cai --ai-json` until `"ok":true`.
3. **Transpile & Execute Embedded Tests:**
   - Emit loop-fused C++20 library functions (no `main()`):
     ```bash
     cai cpp <file>.cai -o <out>.cpp
     ```
   - Emit C++20 with an executable `int main()` runner for all co-located `test` declarations, then compile and run with any C++20 compiler:
     ```bash
     cai cpp <file>.cai --with-tests -o <out>.cpp
     # MSVC:
     cl /nologo /std:c++20 /EHsc <out>.cpp /Fe:run_tests.exe && .\run_tests.exe
     # GCC / Clang:
     g++ -std=c++20 <out>.cpp -o run_tests && ./run_tests
     ```

---

## 3. Strict 1-Way Syntax Rules (Avoid OOD Hallucinations)

- **Always write `=` before a function body:** Every function requires `= expr` after its return type (or after `req <bool>`):
  - Plain function: `fn sq(x:int)int = x * x`
  - With contract: `fn gcd(a:int, b:int)int req a >= 0 && b >= 0 && (a > 0 || b > 0) = ...`
- **No `{}` blocks, no `return`, no trailing `;`:** Function bodies and `if`/`else` branches are pure expressions. Only use `;` after `let x = e1; e2` and between grouped `test` cases (`test f: 1 => 2; 3 => 6`).
- **No `for`/`while` loops or mutable assignment:** Express iteration via fused pipelines over `[T]`, half-open ranges `a..b`, or `str` (where `_` is a 1-character `str`), or define a top-level recursive helper function for stateful loops.
- **No local closures or lambda arrows:**
  - Never write `let f = fn(x:int)int = ...` inside an expression — hoist helper functions to the top level (`fn helper(...)`).
  - Never write `map x => ...` or `map _ => ...` — write the stage expression directly with `_` (e.g. `1..n + 1 | map if _ % 3 == 0 then _ * 3 else _ | sum`).
- **Use `==` inside `req` preconditions:** Single `=` always starts the function body (`req s == "" = []`, never `req s = "" = []`). `req` compiles to a runtime `std::invalid_argument` guard; it is not pattern matching.
- **Nullary reduction stages take no arguments:** `sum`, `count`, `min`, and `max` take zero arguments (`min` and `max` throw `std::runtime_error` on empty sequences). When an empty filtered list needs a fallback value, bind the list first:
  ```rust
  fn min_pos_or(xs:[int], fallback:int)int
    = let ys = xs | filter >0;
      if len(ys) == 0 then fallback else (ys | min)
  ```
- **Operators & types:** Use `&&`, `||`, `!` (never `and`, `or`, `not`, `in`). `int` (`int64_t`) and `float` (`double`) do not coerce implicitly. Wrap pipelines in parentheses when combining with binary operators: `(xs | sum) + 1`, `if (xs | count) == 0 then ...`.
