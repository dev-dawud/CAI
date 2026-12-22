# CAI language specification (v0.4)

CAI is a statically typed, expression-only language for generating C++20. A module contains top-level declarations. The verifier checks the module without running user code or invoking a C++ compiler.

---

## 1. Agent cheatsheet

```text
CAI v0.4 (// comments, expressions only, no blocks, return, lambdas or trailing ';')
Types int float bool str [T] (A,B). No coercions. [] needs context.
Ops + (int/float/str) - * / % == != < <= > >= && || !
fn sq(x:int)int = x*x
fn inc(a:int)int req a>0 ens _>0 = a+1
Optional bool req then ens (_ = result).
let x = e; body
if c then a else b
type Point = { x:float, y:float }
Point(1.0,2.0).x (positional, no cycles)
Tuples (a,b) (no destructuring), t.0, t.0.1, t.0.x. Value equality == !=
extern "<cmath>" fn root(x:float)float = "std::sqrt" req x>=0.0
Or "util.hpp". Optional symbol before contracts, no body.
a..b excludes b. len(x). Checked 0-based xs[i], s[i] (one-byte str).
sub(s,start,end) excludes end (bytes). split(s,sep) keeps empty fields, sep nonempty.
join(xs,sep), contains(s,needle), to_str(x) for int/float/bool/str
Pipes on [T], a..b or str. _ = element.
xs | filter >0 | map *2 | sum
xs | fold((0,0)) (acc.0+_,acc.1+1)
Stages filter P, map E. Terminals any P, all P, sum, count, min, max, fold(init) expr
map -1 subtracts 1. map (-_) negates.
test inc: 1 => 2; 2 => 3
test sq(2)==4
```

---

## 2. Constructs and types

The Section 1 text block costs **397 tokens** in both `o200k_base` and `cl100k_base` with `tiktoken` 0.14.0. The count excludes Markdown fences and surrounding whitespace. The agent guide uses the same section byte for byte.

| Construct | Example | Rule |
| --- | --- | --- |
| Function | `fn twice(x:int)int = x+x` | A single expression follows `=`. Parameters and result have explicit types. |
| Contracts | `req x>=0 ens _>=0` | Optional boolean checks, in this order. The outer `_` in `ens` is the result. |
| Binding | `let y = twice(x); y+1` | Immutable. The initializer sees the previous scope. Shadowing is local. |
| Conditional | `if ok then a else b` | The condition is boolean and the branches have identical types. |
| List | `[1,2]`, `[]` | Homogeneous `[T]`. Empty lists require a type context. |
| Range | `0..len(xs)` | Half-open, empty for reversed or equal bounds. |
| Struct | `type Point = { x:float, y:float }` | Immutable named aggregate. `Point(1.0,2.0).x` selects a field. |
| Tuple | `(Point(1.0,2.0),true)` | An anonymous product of type `(Point,bool)`. Select with `t.0.x` or `t.1`. |
| External function | `extern "lib.hpp" fn origin()Point` | Header declaration with optional C++ name and contracts. |
| Grouped test | `test twice: 1 => 2; 2 => 4` | Separate arguments with commas and cases with semicolons. Use `()` for zero arguments. |
| Expression test | `test twice(3)==6` | Must be boolean. `cpp --with-tests` emits a runner. |

### Value semantics

`int`, `float`, `bool` and `str` map to `std::int64_t`, `double`, `bool` and `std::string`. There are no implicit numeric or string conversions. `[T]` maps to `std::vector<T>`. The C++ backend passes scalars by value, other parameters by const reference and returns results by value.

A struct has 1 to 128 distinct fields. Positional construction must match declaration order, arity and field types. Struct declarations may refer forward to other declarations. The dependency graph must be acyclic, even through list and tuple components. For example, `type Node = { children:[Node] }` is rejected. Two independently named structs remain distinct even if their fields match.

Tuples contain 2 to 128 elements. Type identity depends on the ordered element types. `(x)` groups an expression. There is no unit type, singleton tuple, trailing comma or destructuring. Tuples lower to `std::tuple` and `std::get`. Lists, structs and tuples support componentwise `==` and `!=` on matching types only. They have no ordering operators.

Names for types, ordinary functions and external functions must be distinct and cannot replace builtins. The backend sanitizes C++ keywords, reserved identifiers and user names beginning with `cai_`. Generated names use disjoint prefixes for user identifiers (`cai_id_`), conflicting fields (`cai_f_`) and contract wrappers (`cai_ext_`).

---

## 3. Operators (Precedence High $\rightarrow$ Low) & Built-ins

### A. Operator Precedence Table

| Prec. | Category | Operators / Form | Assoc. | Meaning & Types |
| :---: | :--- | :--- | :---: | :--- |
| **1** | Primary / Grouping | `(e)`, `(e1,e2)`, `[e1, e2]`, literals, `id`, `_` | — | Grouping, list literals, identifiers, pipeline placeholder `_` |
| **2** | Postfix | `f(a, b)`, `xs[i]`, `p.x`, `t.0` | Left | Named call or constructor, field or tuple selection, 0-based list/string indexing (`[T][int] -> T`, `str[int] -> str` one-byte string) |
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

### B. Builtins

All string operations use byte lengths, including embedded NUL bytes. An index or substring boundary may split a UTF-8 sequence. String `+` concatenates two `str` values.

| Call | Argument types and result | Semantics |
| --- | --- | --- |
| `len(x)` | `[T]` or `str` to `int` | Element count or byte length. |
| `sub(s,start,end)` | `(str,int,int)` to `str` | Copy bytes in `[start,end)`. Require `0 <= start <= end <= len(s)` or throw `std::out_of_range`. |
| `split(s,sep)` | `(str,str)` to `[str]` | Match left to right without overlap. Keep leading, adjacent and trailing empty fields. Empty separator throws `std::invalid_argument`. |
| `join(xs,sep)` | `([str],str)` to `str` | Insert the separator only between elements. Empty list returns `""`. Empty separator is valid. |
| `contains(s,needle)` | `(str,str)` to `bool` | Case-sensitive byte search. Empty needle always matches. |
| `to_str(x)` | `int`, `float`, `bool` or `str` to `str` | Decimal integers, shortest round-trip floating-point output from locale-independent `std::to_chars`, lowercase booleans and string identity. Both signs of zero format as `"0"`. |

```cai
test sub("abc",1,1) == ""
test sub("abc",0,3) == "abc"
test sub("a\0b",1,3) == "\0b"
test split("",",") == [""]
test split(",a,,",",") == ["","a","",""]
test split("a\0b","\0") == ["a","b"]
test join([],",") == ""
test contains("abc","")
test contains("a\0b","\0b")
test to_str(3.0) == "3"
test to_str(3.5) == "3.5"
test to_str(-0.0) == "0"
test to_str(false) == "false"
test to_str("ok") + "!" == "ok!"
```

### C. Canonical Pipeline Stages (Strictly Paren-Free)

Pipeline sources may be any `[T]` expression (including `a..b`, which produces `[int]` with zero heap allocation when fused) or a `str` expression (which streams one-byte `str` elements directly over the string without creating an intermediate `std::vector<std::string>`).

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

### D. C++20 header interop

```cai
extern "<cmath>" fn root(x:float)float = "std::sqrt" req x>=0.0 ens _>=0.0
extern "<algorithm>" fn limit(x:int,lo:int,hi:int)int = "std::clamp"
  req lo<=hi ens _>=lo && _<=hi
test root: 9.0 => 3.0
test limit(7,0,4)==4
```

An `extern` has no CAI body. Its optional `= "symbol"` comes before the contracts. Omitting it uses the declared name. Zero parameters are valid. Both strings are validated over their full decoded lengths, including any embedded NUL byte, which is invalid here.

- `"<cmath>"` selects a system header. `"sub/helper.hpp"` selects a quoted header. The path inside either form must be nonempty and contain only `[A-Za-z0-9_./+-]`. Leading `/`, `..` and `//` are forbidden.
- A symbol is an optional leading `::` followed by one or more `::`-separated identifiers matching `[A-Za-z_][A-Za-z0-9_]*`. Each segment excludes C++20 keywords, including `and`, `or`, `not`, `xor`, `bitand`, `bitor`, `compl`, `and_eq`, `or_eq`, `xor_eq` and `not_eq`. No parentheses or template argument lists are allowed. Use deduction for functions such as `std::clamp`.
- The verifier checks declarations and calls against CAI types. Only a native build can resolve the actual headers, symbols and overloads. Use trusted headers and functions. The allowlists constrain emitted syntax and provide no sandbox for native code.

The backend emits required standard headers and system extern headers first, followed by topologically ordered structs with defaulted equality, then quoted local headers. This lets a local header accept and return complete CAI aggregates. Includes are deduplicated against those actually emitted. Conditional helpers, any needed forward declarations, wrappers, ordinary definitions and the optional test runner follow in order.

Contract-free calls use the specified C++ symbol directly. A `req` or `ens` creates an inline `cai_ext_<name>` wrapper. Calls evaluate the precondition before the native call and check the returned value once. A failed `req` throws `std::invalid_argument` and a failed `ens` throws `std::logic_error`. Numeric `to_str` calls request `<charconv>`. Integer, floating-point and boolean conversions use separate helpers.

---

## 4. Deliberately omitted features

- Use expressions instead of statement blocks, `return`, assignment or loops. Braces occur only in a value-struct declaration.
- Use `let` bindings, named helpers, recursion and pipeline stages. There are no lambdas, methods or local function definitions.
- Use `sub(s,a,b)` for a substring. A range mapped through an index produces a list, including `[str]` when indexing a string. Slice syntax is rejected.
- Use `a..b` instead of `range(a,b)`. Only `fold` requires parentheses around its initializer. Other stage arguments are expressions, without a function-call argument list.
- There is no `char`, `null`, generic type declaration or implicit coercion.

---

## 5. Formal Grammar & Disambiguation Rules

```ebnf
Program      := Decl* EOF
Decl         := TypeDecl | FnDecl | ExternDecl | TestDecl
TypeDecl     := "type" IDENT "=" "{" Field ("," Field)* "}"
Field        := IDENT ":" Type
Signature    := "fn" IDENT "(" ParamList? ")" Type
Contracts    := ("req" Expr)? ("ens" Expr)?
FnDecl       := Signature Contracts "=" Expr
ExternDecl   := "extern" STR_LIT Signature ("=" STR_LIT)? Contracts
ParamList    := Param ("," Param)*
Param        := IDENT ":" Type
Type         := "int" | "float" | "bool" | "str" | IDENT | "[" Type "]"
              | "(" Type "," Type ("," Type)* ")"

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
PostfixExpr  := PrimaryExpr ("[" Expr "]" | "." IDENT | "." INT_LIT)*
ArgList      := Expr ("," Expr)*
PrimaryExpr  := INT_LIT | FLOAT_LIT | "true" | "false" | STR_LIT
              | "_" | IDENT ("(" ArgList? ")")? | "[" ArgList? "]"
              | "(" Expr ")" | "(" Expr "," Expr ("," Expr)* ")"
```

### Disambiguation Rules

1. **Lexer Number vs. `..` Disambiguation:** After a postfix dot, digits are always an integer tuple selector. Otherwise, when scanning digits, `.` starts a `FLOAT_LIT` **only** if followed immediately by an ASCII digit (`0–9`). If followed by `.` (as in `1..5` or `0..n`), the lexer finishes `INT_LIT("1")` and scans `..` next.
2. **Grouped `test` vs. Expression `test`:** After `test`, `IDENT ":"` unambiguously selects a grouped function test (`:` never occurs inside `Expr`). Within `TestCase`, top-level unparenthesized `let` is disallowed so `;` unambiguously separates cases (parenthesized `(let x = 1; x + 1)` remains valid). Each `args => expected` case desugars directly to `fn_name(args) == expected`.
3. **Stage Argument Disambiguation (`map -1` vs. Negation, `fold`, & `StageExpr`):**
   - Leading `SectionOp` constructs `(_ <SectionOp> <UnaryExpr>)`: `map -1` means `_ - 1`; `map (-_)` negates elements; trailing binary operators after an `OpSection` (e.g., `filter > n + 1`) trigger a targeted `--ai-json` hint advising explicit `_`.
   - `fold(init) expr` evaluates `init` in the enclosing scope (without the fold's `acc` or `_`) and evaluates `expr` with contextual `acc : typeof(init)` (not a global reserved keyword) and `_ : elem_type`. `fold` is a terminal reduction stage; wrap `(... | fold(...) ...)` in parentheses to pipe a sequence result further.
   - General `StageExpr` (including `if/then/else` and `let`) stops at any top-level `|`.
4. **Bounds-Checked Indexing & Slicing Rejection:** `xs[i]` (`[T] -> T`) and `s[i]` (`str -> str` one-byte string) require `i : int` and throw `std::out_of_range("index out of bounds")` if `i < 0 || i >= len`. Using `..` or `:` inside `[...]` emits a targeted slicing hint.
5. **Postconditions (`ens`) & Nested `_` Shadowing:** `req` must precede `ens`. Inside `ens <bool>`, outer `_` binds to the function's return value (`const auto cai_res`), and any nested pipeline inside `ens` (e.g., `ens _ | all _ > 0`) shadows inner `_` for its stages. Violated `ens` contracts throw `std::logic_error("postcondition failed: <fn_name>")`.
6. **Contextual Empty Lists & Empty Ranges:**
   - Empty list literals `[]` infer `[T]` from function parameters, struct fields, tuple elements, return types, sibling `if/else` branches, `fold(init)` targets, or `==`/`!=` peers.
   - `a..b` with `a >= b` evaluates to an empty `[int]` (`5..2 == []`), both in fused loops and standalone expressions.

7. **Postfix chains.** A field takes an identifier. A tuple selector requires an in-range nonnegative integer literal without leading zeros. `t.0.1`, `t.0.x` and `t.0..t.1` remain distinct from decimals. Calls require named functions or constructors.
8. **Declaration boundaries.** A top-level `type`, `extern`, `fn` or `test` starts the next declaration. There is no trailing semicolon. Comments begin with `//` and run to the end of the line.
9. **Limits.** The parser caps nesting at 64 and binary and postfix chains at 128. Struct field and tuple counts are also bounded by 128.

---

## 6. Complete example program

```cai
type Tile = { label:str, area:float }
extern "<cmath>" fn side(a:float)float = "std::sqrt" req a>=0.0

fn describe(t:Tile)(str,float)
  = (join(split(t.label,"_")," "), side(t.area))

fn labels(ts:[Tile])[str]
  = ts | map describe(_).0

test describe(Tile("blue_tile",16.0)) == ("blue tile",4.0)
test labels([Tile("red",1.0),Tile("sky_blue",9.0)]) == ["red","sky blue"]
test labels([]) == []
```

---

## 7. AI JSON diagnostics

`cai check file.cai --ai-json` emits one line of RFC 3629-compatible UTF-8 JSON. The `ms` field measures lexing, parsing and semantic analysis, excluding file I/O and process startup. A successful check returns `{"ok":true,"ms":0.150}` with the measured time. Failure returns an `err` array with at most five entries. An `omitted` count reports any remaining diagnostics.

| Code | Examples |
| --- | --- |
| `E_LEX` | Invalid token or malformed escape |
| `E_SYNTAX` | Unexpected syntax, malformed tuple, invalid header or C++ symbol |
| `E_NAME` | Undeclared name, duplicate declaration or reserved builtin |
| `E_TYPE` | Mismatched types, unknown fields, invalid selectors, cyclic structs or non-boolean contracts |
| `E_ARITY` | Incorrect argument count for a function, builtin or constructor |
| `E_PIPE` | Invalid stage or misplaced placeholder |
| `E_IO` | Unreadable input file |

```json
{"ok":false,"ms":0.150,"err":[{"code":"E_TYPE","line":3,"col":22,"got":"str","want":"int","hint":"map *2 requires int or float elements"}]}
```
