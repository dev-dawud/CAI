---
name: cai
description: Write, verify, and transpile statically typed CAI v0.3 (.cai) modules to loop-fused C++20 using sub-millisecond --ai-json compiler diagnostics.
---

# CAI v0.3 Agent Skill

Use this skill whenever writing, editing, verifying, or transpiling `.cai` source files. **CAI v0.3** is a statically typed, expression-oriented frontend language that transpiles with zero external dependencies into clean, loop-fused **C++20**.

---

## 1. Canonical CAI v0.3 Surface Syntax Cheatsheet

```text
CAI v0.3 (// comment; no {}/return/lambdas/trailing ';'):
Types: int, float, bool, str, [T]
Ops: + - * / % == != < <= > >= && || !
Fn: fn sq(x:int)int = x * x
  fn f(a:int)int req a>0 ens _>0 = expr (req/ens <bool>; _ in ens=result)
Let: let x = e1; e2
If: if c then a else b
Range & len: a..b, len(x)
Index: xs[i] (T), s[i] (1-char str); bounds-checked
Pipes ([T], a..b, str; _ = elem; op rhs = _ op rhs):
  xs | filter >0 | map *2 | sum
  1..n+1 | map if _ % 2 == 0 then _ else 0 | sum
  s | filter == "a" | count
  Fold: xs | fold(0) acc + _ (fold(init) expr; acc, _)
  Stages: filter P, map E, any P, all P, sum, count, min, max (map -1 is _-1; neg (-_))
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

- **Always write `=` before a function body:** Every function requires `= expr` after its return type (or after optional `req` / `ens`):
  - Plain function: `fn sq(x:int)int = x * x`
  - With contracts (`req` before `ens`): `fn gcd(a:int, b:int)int req a >= 0 && b >= 0 && (a > 0 || b > 0) ens _ > 0 = ...`
- **Contract ordering & equality:** Write `req` before `ens`, never `ens ... req ...`. Inside `ens`, `_` refers to the return value (and inner pipelines like `ens _ | all _ > 0` shadow `_` for stage elements). Use `==` (never single `=`) inside `req`/`ens`; single `=` starts the function body. `req` throws `std::invalid_argument`; `ens` throws `std::logic_error`.
- **No `{}` blocks, no `return`, no trailing `;`:** Function bodies and `if`/`else` branches are pure expressions. Only use `;` after `let x = e1; e2` and between grouped `test` cases (`test f: 1 => 2; 3 => 6`).
- **No `for`/`while` loops or mutable assignment:** Express iteration via fused pipelines over `[T]`, half-open ranges `a..b`, or `str` (where `_` is a 1-character `str`), stateful `fold(init) expr`, or top-level recursive helpers.
- **Stateful `fold(init) expr` rules:**
  - Always put parentheses around `init` ONLY, with the body expression after `)` — never `fold 0 acc + _` and never `fold(0, acc + _)`.
  - No lambdas (`fold(0) (acc, x) => ...` or `fold(0) _ => ...`): write the expression directly with contextual `acc` and `_` (e.g. `coeffs | fold(0.0) acc * x + _`).
  - `fold` is a terminal reduction stage; wrap `(... | fold(...) ...)` in parentheses if piping a sequence result further.
- **Bounds-checked indexing (`xs[i]`, `s[i]`):** Indexing takes a single `int` expression (`[T] -> T`, `str -> 1-char str`) and throws `std::out_of_range("index out of bounds")`. Slicing (`s[0..3]`, `xs[1:3]`) is not supported — use range pipelines like `a..b | map xs[_]`.
- **No local closures or lambda arrows:** Never write `let f = fn(x:int)int = ...` or `map _ => ...` — hoist helpers to top-level `fn helper(...)` or inline the stage expression directly with `_`.
- **Nullary reduction stages take no arguments:** `sum`, `count`, `min`, and `max` take zero arguments (`min`/`max` throw `std::runtime_error` on empty sequences; bind `let ys = ...; if len(ys) == 0 then fallback else (ys | min)` when a fallback is required).
- **Operators & types:** Use `&&`, `||`, `!` (never `and`, `or`, `not`, `in`). `int` (`int64_t`) and `float` (`double`) do not coerce implicitly. Wrap pipelines in parentheses when combining with binary operators: `(xs | sum) + 1`, `if (xs | count) == 0 then ...`.
