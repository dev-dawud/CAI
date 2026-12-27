---
name: cai
description: Write and verify statically typed CAI v0.5 modules and transpile them to C++20 with fused pipelines, TCO, sum types, value maps, and multi-file imports.
---

# CAI v0.5 agent guide

Use this guide to write, repair and transpile `.cai` modules. The first section is shared with the language specification.

---

## 1. Agent cheatsheet

```text
CAI v0.5 (// comments, expressions only, no blocks, return, lambdas or trailing ';')
Types int float bool str [T] {K:V} (A,B) Option[T] Result[T,E]. No coercions; [] {:} None Ok Err need context.
Ops + (int/float/str) - * / % == != < <= > >= && || ! ?
fn sq(x:int)int = x*x
fn inc(a:int)int req a>0 ens _>0 = a+1
Optional bool req then ens (_=return).
let x = e; body
if c then a else b
type Point = { x:float, y:float }
type Tok = Num(int) | Eof
Point(1.0,2.0).x (positional, acyclic). Some None Ok Err, e? propagates.
match t { Num(n) => n, _ => 0 }
Tuples (a,b) (no destructuring), t.0, t.0.1, t.0.x. == !=
Maps {:} {k:v} (K int str bool tuple): get has put del keys.
import "sub/mod.cai". fn main(args:[str])int
extern "<cmath>" fn root(x:float)float = "std::sqrt" req x>=0.0
Or "util.hpp", optional symbol.
a..b excludes b. len(x), 0-based xs[i], NUL-safe byte s[i], zip(xs,ys).
sub(s,start,end) excludes end. split(s,sep) keeps empty, sep nonempty.
join(xs,sep), contains(s,pat), to_str(x) (3.0->"3", -0.0->"0", lowercase bool)
parse_int parse_float. Bits: bit_and bit_or bit_xor bit_not shl logical shr 0..64.
Pipes on [T], a..b, str, zip (_=elem).
xs | filter >0 | map *2 | sum
xs | fold((0,0)) (acc.0+_,acc.1+1)
Stages filter P, map E, sort_by K. Terminals any P, all P, find P, sum, count, min, max, fold(init) expr
map -1 subtracts 1, map (-_) negates.
test inc: 1 => 2; 2 => 3
test sq(2)==4
```

---

## 2. Verify, repair and run

1. Run `cai check file.cai --ai-json`. This checks syntax, imports, types, match exhaustiveness and contracts statically without invoking C++. Success returns `"ok":true` and elapsed `ms`.
2. On failure, read each `code`, optional `file` (for imported modules), `line`, `col`, `got`, `want` and `hint`. Fix the earliest cause and check again. Up to five diagnostics appear per pass, with `omitted` for the rest.
3. Run `cai cpp file.cai -o out.cpp` for a library or standalone CLI executable (when root defines `fn main(args:[str])int`, receiving `argv[1..argc]`). Add `--with-tests` to generate a test runner over root-module `test` declarations (suppressing the CLI wrapper so `test main(["..."]) == 0` runs in-process).

```powershell
cai cpp file.cai --with-tests -o out.cpp
cl /nologo /std:c++20 /EHsc /W4 /WX /permissive- out.cpp /Fe:run_tests.exe
.\run_tests.exe
```

With GCC or Clang, use `g++ -std=c++20 out.cpp -o run_tests && ./run_tests` or the equivalent `clang++` command.

---

## 3. Syntax and repair rules

- An ordinary `fn` ends in `= expr`. No statement blocks, `return`, assignment or trailing semicolon. Use `;` between a `let` initializer and its body, or between grouped test cases. Direct self-tail recursion optimizes to a loop automatically.
- Optional `req` precedes optional `ens`. Use `==` for equality. `req` throws `std::invalid_argument` and `ens` throws `std::logic_error`. In `ens`, `_` is the result until a nested pipeline binds its element.
- Braces occur only in `type` structs, `match` arms, and `{K:V}` map types/literals. Types must be strictly acyclic across structs, sum types, lists, maps, tuples, `Option` and `Result`. Variant constructors are globally unique and cannot be shadowed.
- Use `Option[T]` (`Some(v)`, `None`) and `Result[T, E]` (`Ok(v)`, `Err(e)`) with square brackets `[...]`. Match all variants exhaustively with comma-separated arms (no trailing comma, 1-level patterns only). Use postfix `e?` inside `Option`/`Result`-returning functions only (not in `req`/`ens` or `fn main`).
- Maps `{K:V}` require `int`, `str`, `bool`, or tuple keys (no `float` keys). Empty maps `{:}` need type context. Use `get(m,k)` (returns `Option[V]`), `has(m,k)`, `put(m,k,v)`, `del(m,k)`, `keys(m)`, and `len(m)` — never `m[k]` or direct `m | ...`. Linear `put(acc, k, v)` / `del(acc, k)` in `fold` mutates in place.
- Bind tuples to one name with `let t = ...;` and read `t.0`, `t.1.x` or `t.0.1`. No destructuring, singleton tuples or trailing commas.
- Use `&&`, `||` and `!` for `bool`, and `bit_and`, `bit_or`, `bit_xor`, `bit_not`, `shl`, logical `shr` (`0 <= n < 64`) for 64-bit `int`. Parse strings strictly with `parse_int(s)` and `parse_float(s)` (returning `Option`, rejecting whitespace, `+`, overflow, `NaN`/`Inf`).
- Use `a..b`, `zip(xs, ys)`, pipelines (`filter`, `map`, `sort_by`, `any`, `all`, `find`, `sum`, `count`, `min`, `max`, `fold`) or tail-recursive helpers instead of loops and lambdas. `find` and `fold` are terminal stages.
- Multi-file `import "sub/mod.cai"` loads relative `.cai` files inside the entry directory (no `..`, no cycles, flat namespace with transitive visibility). Only the root module may define `fn main(args:[str])int`.
- An `extern` accepts an optional `= "namespace::symbol"` before contracts and has no body. Use system headers like `"<algorithm>"` or clean relative paths like `"sub/helper.hpp"`.

## 4. Example

```cai
type Entry = { key:str, score:int }

fn parse_entry(line:str)Option[Entry]
  = let parts = split(line, ":");
    if len(parts) != 2 then None
    else Some(Entry(parts[0], parse_int(parts[1])?))

fn top_scores(lines:[str])Option[{str:int}]
  = Some(
      lines
      | map parse_entry(_)?
      | sort_by (-_.score, _.key)
      | fold({:}) put(acc, _.key, _.score)
    )

test top_scores(["b:10", "a:25"]) == Some({"a": 25, "b": 10})
test top_scores(["bad"]) == None
```
