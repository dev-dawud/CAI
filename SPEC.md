# CAI Language Specification (v0.1)

**CAI** (`.cai`) is a statically typed, expression-oriented programming language designed specifically for **Large Language Models (LLMs) and coding agents**. It minimizes BPE token consumption and out-of-distribution (OOD) syntax errors while transpiling with sub-millisecond verification to clean, loop-fused **C++20**.

---

## 1. Compact LLM System-Prompt Cheatsheet

The block below defines the entire CAI v0.1 surface syntax in **~135 BPE tokens** and can be embedded directly as a system prompt for zero-shot code generation:

```text
CAI v0.1 syntax rules (statically typed expression language):
- Types: int (64-bit), float (64-bit), bool, str, [T] (list)
- Function: fn name(a:int, b:int)int req a > 0 = expr   (req contract is optional; no braces/return)
- Local binding: let x = expr; body
- Conditional: if cond then expr1 else expr2
- Built-ins: len(xs), range(start, end)
- Pipelines (paren-free stages, _ is current element; leading op means _ op rhs):
  xs | filter >0 | map *2 | sum
  range(1, n + 1) | filter _ % 2 == 0 | map _ * _ | sum
  Stages: filter P, map E, any P, all P, sum, count, min, max
  Note: map -1 means _ - 1; write map (-_) to negate or map (-1) for constant -1.
- Inline test: test add(2, 3) == 5
```

---

## 2. CAI v0.1 Construct Cheatsheet & BPE Token Notes

| Construct | Canonical Syntax | Example | BPE Token Note (`o200k_base` / `cl100k_base`) |
| :--- | :--- | :--- | :--- |
| **Function** | `fn id(p:T, ...)Ret = Expr` | `fn add(a:int, b:int)int = a + b` | `fn` is 1 token; omits `{`, `return`, `;`, `}` (saves 4–5 tokens/fn) |
| **Contract (`req`)** | `fn id(...)Ret req Cond = Expr` | `fn spd(xs:[int])int req len(xs) > 0 = ...` | `req` is 1 token; compiles to runtime precondition check |
| **Primitive Types** | `int` \| `float` \| `bool` \| `str` | `x:float`, `ok:bool`, `s:str` | Each keyword is 1 BPE token (`float` avoids OOD penalty of `flt` at equal 1-token cost) |
| **List Type & Literal** | `[T]` / `[e1, e2, ...]` | `xs:[int]`, `[1, -2, 3]`, `[]` | `[int]` is 3 tokens; empty `[]` resolves element type contextually (param, return, `if/else`, `==`) |
| **Local Binding** | `let id = Expr; Expr` | `let d = b * b - 4 * a * c; d >= 0` | `let` (1) + `;` (1); whitespace-agnostic (immune to indentation errors) |
| **Conditional** | `if Cond then Expr else Expr` | `if n <= 1 then 1 else n * fact(n - 1)` | `if`, `then`, `else` are 1 token each; causal left-to-right order, no `{}` or `()` |
| **Pipeline (Op Section)** | `Src \| Stage Op Rhs \| ...` | `xs \| filter >0 \| map *2 \| sum` | Paren-free stages save 2 BPE tokens/stage (` >` and ` *` are single BPE tokens) |
| **Pipeline (`_` Expr)** | `Src \| Stage ExprWith_ \| ...` | `xs \| filter _ % 2 == 0 \| map _ * _ + 1` | `_` is 1 token; eliminates 4–7 tokens of lambda parameter boilerplate |
| **Inline Verification** | `test BoolExpr` | `test spd([1, -2, 3]) == 8` | `test` is 1 token; co-located directly below function definitions |
| **Line Comment** | `// ...` | `// Sum of doubled positives` | Ignored by lexer |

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
| **6** | Relational | `<`, `<=`, `>`, `>=` | Left | Ordering comparisons (`int`, `float`, `str` $\rightarrow$ `bool`) |
| **7** | Equality | `==`, `!=` | Left | Value equality on matching types (`T == T` $\rightarrow$ `bool`) |
| **8** | Logical AND | `&&` | Left | Short-circuit boolean AND (`bool && bool` $\rightarrow$ `bool`) |
| **9** | Logical OR | `\|\|` | Left | Short-circuit boolean OR (`bool \|\| bool` $\rightarrow$ `bool`) |
| **10** | Pipeline | `\|` | Left | Left-to-right stream fusion (`[T] \| stage1 \| stage2`) |
| **11** | Binding / Branch | `let x = e1; e2`, `if c then a else b` | Right | Scoped immutable binding and conditional expression |

### B. Built-in Functions

| Built-in | Signature | Semantics & Codegen Behavior |
| :--- | :--- | :--- |
| `len(x)` | `([T]) -> int` or `(str) -> int` | Returns element count or byte length as `int` (`int64_t`). |
| `range(a, b)` | `(int, int) -> [int]` | Half-open integer sequence `[a, a+1, ..., b-1]` (empty if `a >= b`). **Zero-allocation** when used as a pipeline source (`range(1, n) \| ...` fuses directly into `for (int64_t _i = 1; _i < n; ++_i)`). |

### C. Canonical Pipeline Stages (Strictly Paren-Free)

| Stage | Input $\rightarrow$ Output | Example | Semantics |
| :--- | :--- | :--- | :--- |
| `filter <Arg>` | `[T] -> [T]` | `xs \| filter >0` | Keeps elements where `<Arg>` evaluates to `true` (`filter` is 1 BPE token and matches Python/JS/Rust priors). |
| `map <Arg>` | `[T] -> [U]` | `xs \| map _ * 2 + 1` | Transforms each element `x` using `<Arg>`. |
| `any <Arg>` | `[T] -> bool` | `xs \| any <0` | Short-circuits to `true` on first matching element (`false` if empty). |
| `all <Arg>` | `[T] -> bool` | `xs \| all >=0` | Short-circuits to `false` on first non-matching element (`true` if empty). |
| `sum` | `[int]->int` / `[float]->float` | `xs \| sum` | Sum of elements (`0` or `0.0` if empty). |
| `count` | `[T] -> int` | `xs \| filter >0 \| count` | Counts elements passing preceding stages (`0` if empty). |
| `min` | `[int]->int` / `[float]->float` | `xs \| min` | Minimum element; throws `std::runtime_error` on empty sequence. |
| `max` | `[int]->int` / `[float]->float` | `xs \| max` | Maximum element; throws `std::runtime_error` on empty sequence. |

---

## 4. Deliberately Omitted in v0.1 (and How to Express Them)

| Omitted Feature | Why It Is Omitted in v0.1 | Idiomatic CAI Expression |
| :--- | :--- | :--- |
| **`for` / `while` / `do-while` loops** | Imperative loop headers require mutable counters, braces/indentation, and invite off-by-one bugs while wasting 8–15 tokens per loop. | Use **fused pipelines** (`range(0, n) \| filter ... \| map ... \| sum`) for iteration — which compile to a single flat C++20 `for` loop — or **recursion** for stateful step loops (e.g., Collatz, GCD). |
| **Mutable state (`var`, `=`, `+=`, `++`)** | Tracking variable mutations across branches degrades LLM accuracy and prevents safe loop fusion. | Chain immutable `let x = ...; ...` bindings, conditional expressions, and pipeline accumulators. |
| **Statement blocks `{}` & `return`** | Braces, semicolons on every line, and explicit `return` keywords account for 20–35% of C++/Rust/Java tokens without adding semantics. | Every function body and `if`/`else` branch is a pure expression (`fn f(x:int)int = x + 1`). |
| **Explicit lambda syntax (`x => ...`, `lambda x:`)** | Closure parameter lists and arrows add 3–7 tokens per higher-order call and force nested parenthesis matching. | Operator sections (`filter >0`, `map *2`) and implicit `_` placeholder (`filter _ % 2 == 0`). |
| **Dual/optional stage parentheses** | Allowing both `filter(>0)` and `filter >0` fragments canonical training/prompt distributions. | Strictly **one** canonical paren-free stage form separated by `\|`. |
| **Implicit numeric/boolean coercions & `null`** | Silent `int` $\leftrightarrow$ `float` or truthy-integer conversions cause subtle runtime bugs in generated C++. | Explicit comparisons (`len(xs) > 0`, `x != 0`) and strict static typing (`int` = `int64_t`, `float` = `double`). |

---

## 5. Formal LL(1) Grammar & Disambiguation Rules

```ebnf
Program      := Decl* EOF
Decl         := FnDecl | TestDecl

FnDecl       := "fn" IDENT "(" ParamList? ")" Type ("req" Expr)? "=" Expr
ParamList    := Param ("," Param)*
Param        := IDENT ":" Type
Type         := "int" | "float" | "bool" | "str" | "[" Type "]"

TestDecl     := "test" Expr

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
RelExpr      := AddExpr (("<" | "<=" | ">" | ">=") AddExpr)*
AddExpr      := MulExpr (("+" | "-") MulExpr)*
MulExpr      := UnaryExpr (("*" | "/" | "%") UnaryExpr)*
UnaryExpr    := ("!" | "-") UnaryExpr | PostfixExpr
PostfixExpr  := PrimaryExpr ( "(" ArgList? ")" | "[" Expr "]" )*
ArgList      := Expr ("," Expr)*
PrimaryExpr  := INT_LIT | FLOAT_LIT | "true" | "false" | STR_LIT
              | "_" | IDENT | "[" ArgList? "]" | "(" Expr ")"
```

### Stage Argument Disambiguation (`map -1` vs. Negation)
1. **Leading Binary/Section Operator (`OpSection`):** If the token immediately following `filter`, `map`, `any`, or `all` is one of `SectionOp` (`+`, `-`, `*`, `/`, `%`, `==`, `!=`, `<`, `<=`, `>`, `>=`), the parser deterministically constructs `(_ <SectionOp> <UnaryExpr>)`:
   - `map +1` $\rightarrow$ `_ + 1`
   - `map -1` $\rightarrow$ `_ - 1` (subtraction, symmetric with `map +1`)
   - `map *-1` $\rightarrow$ `_ * (-1)`
   - `filter >-5` $\rightarrow$ `_ > (-5)`
   - Using `_` on the right-hand side of an `OpSection` (e.g., `map -_`) is rejected by semantic analysis with a targeted fix hint (`write 'map (-_)' or 'map *-1' to negate elements`).
   - An `OpSection` takes a single `UnaryExpr` operand; if followed by another binary operator (e.g., `filter > n + 1`), the parser emits a targeted `--ai-json` hint advising explicit `_` (`write 'filter _ > n + 1'`).
2. **General Stage Expression (`StageExpr`):** If the stage argument starts with `if`, `let`, `_`, an identifier, a literal, `!`, or `(`, it is parsed as a `StageExpr` that **always stops at a top-level `|`** (so `xs | map if _ > 10 then 10 else _ | count` unambiguously feeds `map` into `count`; nested pipelines inside a stage require parentheses `(...)`):
   - `filter _ % 2 == 0 && _ > 0` $\rightarrow$ `((_ % 2) == 0) && (_ > 0)`
   - `map if _ > 10 then 10 else _` $\rightarrow$ clamps each element before the next `|` stage
   - `map (-_)` $\rightarrow$ `-(_)` (unary negation of each element)
   - `map (-1)` $\rightarrow$ `-1` (maps every element to constant `-1`)
3. **Contextual Empty List Typing & String Indexing:**
   - Empty list literals `[]` infer `[T]` from expected type context (function parameter type, function return type, sibling branch in `if/then/else`, or `==`/`!=` peer operand).
   - Indexing a `str` (`s[i]` with `i:int`) produces a 1-character `str` (CAI has no separate `char` primitive).

---

## 6. Complete Example Program

```rust
// Doubles all positive numbers and returns their sum
fn spd(xs:[int])int
  req len(xs) > 0
  = xs | filter >0 | map *2 | sum

fn fact(n:int)int
  req n >= 0
  = if n <= 1 then 1 else n * fact(n - 1)

fn even_sq_sum(n:int)int
  = range(1, n + 1) | filter _ % 2 == 0 | map _ * _ | sum

test spd([1, -2, 3]) == 8
test fact(5) == 120
test even_sq_sum(6) == 56
```

---

## 7. AI JSON Diagnostics Format (`--ai-json`)

When invoked via `cai check file.cai --ai-json`, the compiler emits a single-line JSON payload optimized for minimal agent feedback token cost:

```json
{"ok":false,"ms":0.18,"err":[{"code":"E_TYPE","line":3,"col":22,"got":"str","want":"int","hint":"map *2 requires int or float elements"}]}
```
