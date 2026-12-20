# CAI Language Specification (v0.3)

**CAI** (`.cai`) is a statically typed, expression-oriented programming language designed specifically for **Large Language Models (LLMs) and coding agents**. It minimizes BPE token consumption and out-of-distribution (OOD) syntax errors while transpiling with sub-millisecond verification to clean, loop-fused **C++20**.

---

## 1. Compact LLM System-Prompt Cheatsheet

The block below defines the entire CAI v0.3 surface syntax in **295 BPE tokens** (`o200k_base`; `294` in `cl100k_base`) without using `|` as a meta-separator, and can be embedded directly as a system prompt for zero-shot code generation:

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

## 2. CAI v0.3 Construct Cheatsheet & BPE Token Notes

| Construct | Canonical Syntax | Example | BPE Token Note (`o200k_base` / `cl100k_base`) |
| :--- | :--- | :--- | :--- |
| **Function** | `fn id(p:T, ...)Ret = Expr` | `fn add(a:int, b:int)int = a + b` | `fn` is 1 token; omits `{`, `return`, `;`, `}` (saves 4–5 tokens/fn) |
| **Precondition (`req`)** | `fn id(...)Ret req Cond = Expr` | `fn spd(xs:[int])int req len(xs) > 0 = ...` | `req` is 1 token; compiles to `std::invalid_argument` runtime check |
| **Postcondition (`ens`)** | `fn id(...)Ret [req C] ens Cond = Expr` | `fn abs_v(x:int)int ens _ >= 0 = ...` | `ens` is 1 token; `_` is return value; compiles to `std::logic_error` check |
| **Primitive Types** | `int` / `float` / `bool` / `str` | `x:float`, `ok:bool`, `s:str` | Each keyword is 1 BPE token (`float` avoids OOD penalty of `flt`) |
| **List Type & Literal** | `[T]` / `[e1, e2, ...]` | `xs:[int]`, `[1, -2, 3]`, `[]` | `[int]` is 3 tokens; empty `[]` resolves element type contextually |
| **Bounds-Checked Index** | `xs[i]` / `s[i]` | `xs[_ - 1] < xs[_]`, `s[len(s) - 1 - _]` | Throws `std::out_of_range("index out of bounds")`; `s[i]` returns 1-char `str` |
| **Half-Open Range** | `Start .. End` | `0..len(xs)`, `1..n + 1` | `..` is 1 BPE token (replaces `range(a, b)`, saving 3 tokens/range; empty if `a >= b`) |
| **Local Binding** | `let id = Expr; Expr` | `let d = b * b - 4 * a * c; d >= 0` | `let` (1) + `;` (1); whitespace-agnostic (immune to indentation errors) |
| **Conditional** | `if Cond then Expr else Expr` | `if n <= 1 then 1 else n * fact(n - 1)` | `if`, `then`, `else` are 1 token each; causal left-to-right order |
| **Pipeline (`[T]` / `a..b`)** | `Src \| Stage Arg \| ...` | `1..n + 1 \| filter _ % 2 == 0 \| map _ * _ \| sum` | Paren-free stages save 2 BPE tokens/stage; `a..b` fuses with 0 allocations |
| **Stateful Fold (`fold`)** | `Src \| ... \| fold(Init) Expr` | `coeffs \| fold(0.0) acc * x + _` | Single-loop fused stateful reduction using contextual `acc` and `_` (terminal stage) |
| **Pipeline (`str` Source)** | `Str \| Stage Arg \| ...` | `s \| filter == ch \| count` | Iterates `str` directly with `_ : str` (1-char string); 7 tokens vs. 16 in v0.1 |
| **Grouped Function Test** | `test fn: args => out; ...` | `test fact: 0 => 1; 1 => 1; 6 => 720` | Eliminates repeated `test fn(...)` wrappers (`=>` is 1 token; `,` separates args, `;` separates cases) |
| **Expression Test** | `test BoolExpr` | `test (1..5 \| sum) == 10` | General 1-line boolean invariant check |

---

## 3. Operators (Precedence High $\rightarrow$ Low) & Built-ins

### A. Operator Precedence Table

| Prec. | Category | Operators / Form | Assoc. | Meaning & Types |
| :---: | :--- | :--- | :---: | :--- |
| **1** | Primary / Grouping | `(e)`, `[e1, e2]`, literals, `id`, `_` | — | Grouping, list literals, identifiers, pipeline placeholder `_` |
| **2** | Postfix | `f(a, b)`, `xs[i]` | Left | Function call, 0-based list/string indexing (`[T][int] -> T`, `str[int] -> str` 1-char string) |
| **3** | Unary Prefix | `-x`, `!x` | Right | Numeric negation (`int`/`float`), logical NOT (`bool`) |
| **4** | Multiplicative | `*`, `/`, `%` | Left | Multiply, divide (`int`/`float`), modulo (`%` on `int`) |
| **5** | Additive | `+`, `-` | Left | Add/subtract (`int`/`float`), string concatenation (`str + str`) |
| **6** | Half-Open Range | `a..b` | None | Half-open integer sequence `[a, b)` (`int .. int -> [int]`; empty if `a >= b`; fuses to `for` loop in pipelines) |
| **7** | Relational | `<`, `<=`, `>`, `>=` | Left | Ordering comparisons (`int`, `float`, `str` $\rightarrow$ `bool`) |
| **8** | Equality | `==`, `!=` | Left | Value equality on matching types (`T == T` $\rightarrow$ `bool`) |
| **9** | Logical AND | `&&` | Left | Short-circuit boolean AND (`bool && bool` $\rightarrow$ `bool`) |
| **10** | Logical OR | `\|\|` | Left | Short-circuit boolean OR (`bool \|\| bool` $\rightarrow$ `bool`) |
| **11** | Pipeline | `\|` | Left | Left-to-right stream fusion (`[T]` or `str` $\rightarrow$ stages) |
| **12** | Binding / Branch | `let x = e1; e2`, `if c then a else b` | Right | Scoped immutable binding and conditional expression |

### B. Built-in Function

| Built-in | Signature | Semantics |
| :--- | :--- | :--- |
| `len(x)` | `([T]) -> int` or `(str) -> int` | Returns element count or byte length as `int` (`int64_t`). *(Note: v0.1 `range(a, b)` was replaced in v0.2 by `a..b`.)* |

### C. Canonical Pipeline Stages (Strictly Paren-Free)

Pipeline sources may be any `[T]` expression (including `a..b`, which produces `[int]` with zero heap allocation when fused) or a `str` expression (which streams 1-character `str` elements directly over the string without creating an intermediate `std::vector<std::string>`).

| Stage | Input $\rightarrow$ Output | Example | Semantics |
| :--- | :--- | :--- | :--- |
| `filter <Arg>` | `[T] -> [T]` or `str -> [str]` | `s \| filter == ch` | Keeps elements where `<Arg>` evaluates to `true`. |
| `map <Arg>` | `[T] -> [U]` or `str -> [U]` | `xs \| map _ * 2 + 1` | Transforms each element using `<Arg>`. |
| `any <Arg>` | `[T] / str -> bool` | `xs \| any <0` | Short-circuits to `true` on first matching element (`false` if empty). |
| `all <Arg>` | `[T] / str -> bool` | `xs \| all >=0` | Short-circuits to `false` on first non-matching element (`true` if empty). |
| `sum` | `[int]->int` / `[float]->float` | `1..n + 1 \| sum` | Sum of numeric elements (`0` or `0.0` if empty). |
| `count` | `[T] / str -> int` | `s \| filter == "a" \| count` | Counts elements passing preceding stages (`0` if empty). |
| `min` | `[int]->int` / `[float]->float` | `xs \| min` | Minimum element; throws `std::runtime_error` on empty sequence. |
| `max` | `[int]->int` / `[float]->float` | `xs \| max` | Maximum element; throws `std::runtime_error` on empty sequence. |
| `fold(Init) <Expr>` | `[T] / str -> A` | `coeffs \| fold(0.0) acc * x + _` | Terminal stateful loop-fused reduction (`Init : A`, contextual `acc : A`, `_ : T`, `<Expr> : A`). |

---

## 4. Deliberately Omitted in v0.3 (and How to Express Them)

| Omitted Feature | Why It Is Omitted | Idiomatic CAI Expression |
| :--- | :--- | :--- |
| **`for` / `while` / `do-while` loops** | Imperative loop headers require mutable counters, braces/indentation, and cost 8–15 extra tokens per loop. | Use **fused pipelines** (`0..n \| filter ... \| map ... \| sum`, `coeffs \| fold(0.0) acc * x + _`) or **recursion**. |
| **Mutable state (`var`, `=`, `+=`, `++`)** | Variable mutation tracking degrades LLM reasoning and blocks safe loop fusion. | Chain immutable `let x = ...; ...` bindings and `fold(init) expr` accumulators. |
| **Statement blocks `{}` & `return`** | Pure syntactic boilerplate accounting for 20–35% of C++/Rust/Java tokens. | Every function body and `if`/`else` branch is a pure expression (`fn f(x:int)int = x + 1`). |
| **Explicit lambdas (`x => ...`, `lambda x:`)** | Closure headers add 3–7 tokens per stage and force nested parentheses. | Operator sections (`filter >0`, `map *2`), implicit `_`, and contextual `acc` in `fold(init) expr`. |
| **Slice syntax (`xs[a..b]`, `xs[a:b]`)** | Single-index `xs[i]` / `s[i]` is bounds-checked (`std::out_of_range`) and avoids slice-copy overhead. | Express sub-ranges via zero-allocation range pipelines (`a..b \| map xs[_]`). |
| **Legacy `range(a, b)` & stage parens** | Multiple ways to write ranges or pipeline stages split LLM token distributions. | Strictly `a..b` for ranges and paren-free pipeline stages; compiler emits `--ai-json` migration hints if old forms are used. |
| **Implicit coercions, `char` & `null`** | Silent `int` $\leftrightarrow$ `float`, separate `char` vs. `str`, or `null` cause subtle C++ bugs. | Strict static types (`int` = `int64_t`, `float` = `double`); `s[i]` and `s \| ...` use 1-character `str`. |

---

## 5. Formal Grammar & Disambiguation Rules

```ebnf
Program      := Decl* EOF
Decl         := FnDecl | TestDecl

FnDecl       := "fn" IDENT "(" ParamList? ")" Type ("req" Expr)? ("ens" Expr)? "=" Expr
ParamList    := Param ("," Param)*
Param        := IDENT ":" Type
Type         := "int" | "float" | "bool" | "str" | "[" Type "]"

TestDecl     := "test" IDENT ":" TestCase (";" TestCase)*
              | "test" Expr
TestCase     := "(" ")" "=>" TestExpr
              | TestExpr ("," TestExpr)* "=>" TestExpr
TestExpr     := IfTestExpr | PipeExpr
IfTestExpr   := "if" TestExpr "then" TestExpr "else" TestExpr

Expr         := LetExpr | IfExpr | PipeExpr
LetExpr      := "let" IDENT "=" Expr ";" Expr
IfExpr       := "if" Expr "then" Expr "else" Expr

PipeExpr     := OrExpr ("|" PipeStage)*
PipeStage    := ("filter" | "map" | "any" | "all") StageArg
              | "fold" "(" Expr ")" StageExpr
              | "sum" | "count" | "min" | "max"

StageArg     := OpSection | StageExpr
StageExpr    := "let" IDENT "=" StageExpr ";" StageExpr
              | "if" StageExpr "then" StageExpr "else" StageExpr
              | OrExpr
OpSection    := SectionOp UnaryExpr
SectionOp    := "==" | "!=" | "<" | "<=" | ">" | ">=" | "+" | "-" | "*" | "/" | "%"

OrExpr       := AndExpr ("||" AndExpr)*
AndExpr      := EqExpr ("&&" EqExpr)*
EqExpr       := RelExpr (("==" | "!=") RelExpr)*
RelExpr      := RangeExpr (("<" | "<=" | ">" | ">=") RangeExpr)*
RangeExpr    := AddExpr (".." AddExpr)?
AddExpr      := MulExpr (("+" | "-") MulExpr)*
MulExpr      := UnaryExpr (("*" | "/" | "%") UnaryExpr)*
UnaryExpr    := ("!" | "-") UnaryExpr | PostfixExpr
PostfixExpr  := PrimaryExpr ( "(" ArgList? ")" | "[" Expr "]" )*
ArgList      := Expr ("," Expr)*
PrimaryExpr  := INT_LIT | FLOAT_LIT | "true" | "false" | STR_LIT
              | "_" | IDENT | "[" ArgList? "]" | "(" Expr ")"
```

### Disambiguation Rules
1. **Lexer Number vs. `..` Disambiguation:** When scanning digits, `.` starts a `FLOAT_LIT` **only** if followed immediately by an ASCII digit (`0–9`). If followed by `.` (as in `1..5` or `0..n`), the lexer finishes `INT_LIT("1")` and scans `..` next.
2. **Grouped `test` vs. Expression `test`:** After `test`, `IDENT ":"` unambiguously selects a grouped function test (`:` never occurs inside `Expr`). Within `TestCase`, top-level unparenthesized `let` is disallowed so `;` unambiguously separates cases (parenthesized `(let x = 1; x + 1)` remains valid). Each `args => expected` case desugars directly to `fn_name(args) == expected`.
3. **Stage Argument Disambiguation (`map -1` vs. Negation, `fold`, & `StageExpr`):**
   - Leading `SectionOp` constructs `(_ <SectionOp> <UnaryExpr>)`: `map -1` means `_ - 1`; `map (-_)` negates elements; trailing binary operators after an `OpSection` (e.g., `filter > n + 1`) trigger a targeted `--ai-json` hint advising explicit `_`.
   - `fold(init) expr` evaluates `init` in the enclosing scope (without the fold's `acc` or `_`) and evaluates `expr` with contextual `acc : typeof(init)` (not a global reserved keyword) and `_ : elem_type`. `fold` is a terminal reduction stage; wrap `(... | fold(...) ...)` in parentheses to pipe a sequence result further.
   - General `StageExpr` (including `if/then/else` and `let`) stops at any top-level `|`.
4. **Bounds-Checked Indexing & Slicing Rejection:** `xs[i]` (`[T] -> T`) and `s[i]` (`str -> str` 1-char string) require `i : int` and throw `std::out_of_range("index out of bounds")` if `i < 0 || i >= len`. Using `..` or `:` inside `[...]` emits a targeted slicing hint.
5. **Postconditions (`ens`) & Nested `_` Shadowing:** `req` must precede `ens`. Inside `ens <bool>`, outer `_` binds to the function's return value (`const auto cai_res`), and any nested pipeline inside `ens` (e.g., `ens _ | all _ > 0`) shadows inner `_` for its stages. Violated `ens` contracts throw `std::logic_error("postcondition failed: <fn_name>")`.
6. **Contextual Empty Lists & Empty Ranges:**
   - Empty list literals `[]` infer `[T]` from function parameters, return types, sibling `if/else` branches, `fold(init)` targets, or `==`/`!=` peers.
   - `a..b` with `a >= b` evaluates to an empty `[int]` (`5..2 == []`), both in fused loops and standalone expressions.

---

## 6. Complete Example Program (CAI v0.3)

```rust
fn spd(xs:[int])int
  req len(xs) > 0
  ens _ >= 0
  = xs | filter >0 | map *2 | sum

fn horner(coeffs:[float], x:float)float
  = coeffs | fold(0.0) acc * x + _

fn is_palindrome(s:str)bool
  = 0..len(s) / 2 | all s[_] == s[len(s) - 1 - _]

test spd: [1, -2, 3] => 8; [-5, -1] => 0; [10] => 20
test horner: [2.0, -3.0, 1.0], 4.0 => 21.0; [], 4.0 => 0.0
test is_palindrome: "racecar" => true; "abc" => false; "" => true
```

---

## 7. AI JSON Diagnostics Format (`--ai-json`)

When invoked via `cai check file.cai --ai-json`, the compiler emits a single-line JSON payload optimized for minimal agent feedback token cost (capped at **5 diagnostics** per turn; if more occur, `"omitted": <N>` reports the suppressed tail count):

```json
{"ok":false,"ms":0.150,"err":[{"code":"E_TYPE","line":3,"col":22,"got":"str","want":"int","hint":"map *2 requires int or float elements"}]}
```
