# CAI Language Specification (v0.2)

**CAI** (`.cai`) is a statically typed, expression-oriented programming language designed specifically for **Large Language Models (LLMs) and coding agents**. It minimizes BPE token consumption and out-of-distribution (OOD) syntax errors while transpiling with sub-millisecond verification to clean, loop-fused **C++20**.

---

## 1. Compact LLM System-Prompt Cheatsheet

The block below defines the entire CAI v0.2 surface syntax in **260 BPE tokens** (`o200k_base` & `cl100k_base`) without using `|` as a meta-separator, and can be embedded directly as a system prompt for zero-shot code generation:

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

## 2. CAI v0.2 Construct Cheatsheet & BPE Token Notes

| Construct | Canonical Syntax | Example | BPE Token Note (`o200k_base` / `cl100k_base`) |
| :--- | :--- | :--- | :--- |
| **Function** | `fn id(p:T, ...)Ret = Expr` | `fn add(a:int, b:int)int = a + b` | `fn` is 1 token; omits `{`, `return`, `;`, `}` (saves 4–5 tokens/fn) |
| **Contract (`req`)** | `fn id(...)Ret req Cond = Expr` | `fn spd(xs:[int])int req len(xs) > 0 = ...` | `req` is 1 token; compiles to runtime precondition check |
| **Primitive Types** | `int` / `float` / `bool` / `str` | `x:float`, `ok:bool`, `s:str` | Each keyword is 1 BPE token (`float` avoids OOD penalty of `flt`) |
| **List Type & Literal** | `[T]` / `[e1, e2, ...]` | `xs:[int]`, `[1, -2, 3]`, `[]` | `[int]` is 3 tokens; empty `[]` resolves element type contextually |
| **Half-Open Range** | `Start .. End` | `0..len(xs)`, `1..n + 1` | `..` is 1 BPE token (replaces `range(a, b)`, saving 3 tokens/range; empty if `a >= b`) |
| **Local Binding** | `let id = Expr; Expr` | `let d = b * b - 4 * a * c; d >= 0` | `let` (1) + `;` (1); whitespace-agnostic (immune to indentation errors) |
| **Conditional** | `if Cond then Expr else Expr` | `if n <= 1 then 1 else n * fact(n - 1)` | `if`, `then`, `else` are 1 token each; causal left-to-right order |
| **Pipeline (`[T]` / `a..b`)** | `Src \| Stage Arg \| ...` | `1..n + 1 \| filter _ % 2 == 0 \| map _ * _ \| sum` | Paren-free stages save 2 BPE tokens/stage; `a..b` fuses with 0 allocations |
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

---

## 4. Deliberately Omitted in v0.2 (and How to Express Them)

| Omitted Feature | Why It Is Omitted | Idiomatic CAI Expression |
| :--- | :--- | :--- |
| **`for` / `while` / `do-while` loops** | Imperative loop headers require mutable counters, braces/indentation, and cost 8–15 extra tokens per loop. | Use **fused pipelines** (`0..n \| filter ... \| map ... \| sum`, `s \| filter ... \| count`) or **recursion** for stateful step loops. |
| **Mutable state (`var`, `=`, `+=`, `++`)** | Variable mutation tracking degrades LLM reasoning and blocks safe loop fusion. | Chain immutable `let x = ...; ...` bindings and pipeline accumulators. |
| **Statement blocks `{}` & `return`** | Pure syntactic boilerplate accounting for 20–35% of C++/Rust/Java tokens. | Every function body and `if`/`else` branch is a pure expression (`fn f(x:int)int = x + 1`). |
| **Explicit lambdas (`x => ...`, `lambda x:`)** | Closure headers add 3–7 tokens per stage and force nested parentheses. | Operator sections (`filter >0`, `map *2`) and implicit `_` placeholder (`filter _ % 2 == 0`). |
| **Legacy `range(a, b)` & stage parens** | Multiple ways to write ranges or pipeline stages split LLM token distributions. | Strictly `a..b` for ranges and paren-free pipeline stages; compiler emits `--ai-json` migration hints if old forms are used. |
| **Implicit coercions, `char` & `null`** | Silent `int` $\leftrightarrow$ `float`, separate `char` vs. `str`, or `null` cause subtle C++ bugs. | Strict static types (`int` = `int64_t`, `float` = `double`); `s[i]` and `s \| ...` use 1-character `str`. |

---

## 5. Formal Grammar & Disambiguation Rules

```ebnf
Program      := Decl* EOF
Decl         := FnDecl | TestDecl

FnDecl       := "fn" IDENT "(" ParamList? ")" Type ("req" Expr)? "=" Expr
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
3. **Stage Argument Disambiguation (`map -1` vs. Negation & `StageExpr`):**
   - Leading `SectionOp` constructs `(_ <SectionOp> <UnaryExpr>)`: `map -1` means `_ - 1`; `map (-_)` negates elements; trailing binary operators after an `OpSection` (e.g., `filter > n + 1`) trigger a targeted `--ai-json` hint advising explicit `_`.
   - General `StageExpr` (including `if/then/else` and `let`) stops at any top-level `|`.
4. **Contextual Empty Lists & Empty Ranges:**
   - Empty list literals `[]` infer `[T]` from function parameters, return types, sibling `if/else` branches, or `==`/`!=` peers.
   - `a..b` with `a >= b` evaluates to an empty `[int]` (`5..2 == []`), both in fused loops and standalone expressions.

---

## 6. Complete Example Program (CAI v0.2)

```rust
fn spd(xs:[int])int
  req len(xs) > 0
  = xs | filter >0 | map *2 | sum

fn even_sq_sum(n:int)int
  req n >= 0
  = 1..n + 1 | filter _ % 2 == 0 | map _ * _ | sum

fn count_char(s:str, ch:str)int
  req len(ch) == 1
  = s | filter == ch | count

test spd: [1, -2, 3] => 8; [-5, -1] => 0; [10] => 20
test even_sq_sum: 6 => 56; 0 => 0; 1 => 0
test count_char: "banana", "a" => 3; "banana", "z" => 0; "", "a" => 0
```

---

## 7. AI JSON Diagnostics Format (`--ai-json`)

When invoked via `cai check file.cai --ai-json`, the compiler emits a single-line JSON payload optimized for minimal agent feedback token cost (capped at **5 diagnostics** per turn; if more occur, `"omitted": <N>` reports the suppressed tail count):

```json
{"ok":false,"ms":0.150,"err":[{"code":"E_TYPE","line":3,"col":22,"got":"str","want":"int","hint":"map *2 requires int or float elements"}]}
```
