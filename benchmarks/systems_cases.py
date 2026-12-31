"""Shared black-box systems & algebraic cases for E21-E30. Never imported into live prompts."""

from __future__ import annotations

import math
import random
from collections import namedtuple
from typing import Any

Hop = namedtuple("Hop", "src dst bytes")
Trial = namedtuple("Trial", "name tier score")
Edge = namedtuple("Edge", "from_id to_id")

MASK32 = 0xFFFFFFFF
FNV32_OFFSET = 2166136261
FNV32_PRIME = 16777619
MIN_INT, MAX_INT = -(2**63), 2**63 - 1

Case = tuple[tuple[Any, ...], Any]


def _trunc_div(a: int, b: int) -> int:
    q = abs(a) // abs(b)
    return -q if (a < 0) ^ (b < 0) else q


def _xorshift32_step(s: int) -> int:
    s &= MASK32
    s = (s ^ ((s << 13) & MASK32)) & MASK32
    s = s ^ (s >> 17)
    s = (s ^ ((s << 5) & MASK32)) & MASK32
    return s


def _oracle_lcg_orbit(seed: int, steps: int, mask: int) -> int:
    s = seed & MASK32
    hits = 0
    for _ in range(steps):
        s = _xorshift32_step(s)
        if (s & mask) == mask:
            hits += 1
    return hits


def _oracle_vm_eval(instrs: list[str]) -> int | None:
    acc, reg = 0, 0
    for raw in instrs:
        if raw == "neg":
            acc = -acc
        elif raw == "swap":
            acc, reg = reg, acc
        elif raw == "add_reg":
            acc += reg
        elif raw == "halt":
            return acc
        else:
            parts = raw.split(" ")
            if len(parts) != 2:
                return None
            op, num_s = parts
            if op not in ("set", "add", "sub", "mul", "div") or not num_s:
                return None
            digits = num_s[1:] if num_s.startswith("-") else num_s
            if not digits or not digits.isascii() or not digits.isdigit():
                return None
            val = int(num_s, 10)
            if not (MIN_INT <= val <= MAX_INT):
                return None
            if op == "set":
                acc = val
            elif op == "add":
                acc += val
            elif op == "sub":
                acc -= val
            elif op == "mul":
                acc *= val
            else:
                if val == 0:
                    return None
                acc = _trunc_div(acc, val)
    return acc


def _strict_int(s: str) -> int | None:
    if not s:
        return None
    digits = s[1:] if s.startswith("-") else s
    if not digits or not digits.isascii() or not digits.isdigit():
        return None
    v = int(s, 10)
    return v if MIN_INT <= v <= MAX_INT else None


def _strict_float(s: str) -> float | None:
    if not s or s != s.strip() or s.startswith("+") or "_" in s:
        return None
    low = s.lower()
    if "nan" in low or "inf" in low or "0x" in low:
        return None
    try:
        v = float(s)
    except ValueError:
        return None
    if not math.isfinite(v):
        return None
    return 0.0 if v == 0.0 else v


def _oracle_parse_endpoint(spec: str) -> tuple[bool, str]:
    at_parts = spec.split("@")
    if len(at_parts) != 2:
        return (False, "ERR_FMT")
    left, timeout_s = at_parts
    col_parts = left.split(":")
    if len(col_parts) != 2:
        return (False, "ERR_FMT")
    host, port_s = col_parts
    if (
        not host
        or host[0] in ".-"
        or host[-1] in ".-"
        or not all(c.isascii() and (c.isalnum() or c in ".-") for c in host)
    ):
        return (False, "ERR_HOST")
    port = _strict_int(port_s)
    if port is None or not (1 <= port <= 65535):
        return (False, "ERR_PORT")
    timeout = _strict_float(timeout_s)
    if timeout is None or not (0.0 < timeout <= 60.0):
        return (False, "ERR_TIMEOUT")
    return (True, f"{host}:{port}@{timeout_s}")


def _oracle_inventory_sync(
    initial: list[tuple[str, int]], deltas: list[tuple[str, int]]
) -> dict[str, int]:
    stock: dict[str, int] = {}
    for sku, qty in initial:
        stock[sku] = stock.get(sku, 0) + qty
    for sku, d in deltas:
        nxt = stock.get(sku, 0) + d
        if nxt <= 0:
            stock.pop(sku, None)
        else:
            stock[sku] = nxt
    return dict(sorted(stock.items()))


def _oracle_route_matrix(hops: list[Hop], min_bytes: int) -> list[str]:
    totals: dict[tuple[str, str], int] = {}
    for h in hops:
        if h.src != h.dst:
            key = (h.src, h.dst)
            totals[key] = totals.get(key, 0) + h.bytes
    return [f"{s}->{d}:{b}" for (s, d), b in sorted(totals.items()) if b >= min_bytes]


def _oracle_leaderboard(xs: list[Trial], top_k: int) -> list[str]:
    ranked = sorted(xs, key=lambda t: (t.tier, -t.score))
    return [t.name for t in ranked[:top_k]]


def _oracle_first_breach(actual: list[int], limit: list[int], max_over: int) -> tuple[int, int] | None:
    for i, (a, lim) in enumerate(zip(actual, limit)):
        diff = a - lim
        if diff > max_over:
            return (i, diff)
    return None


def _fnv1a_32_words(words: list[int]) -> int:
    h = FNV32_OFFSET
    for w in words:
        h = ((h ^ (w & MASK32)) * FNV32_PRIME) & MASK32
    return h


def make_packet_header(version: int, channel: int, length: int, words: list[int]) -> int:
    tag = (~_fnv1a_32_words(words)) & MASK32
    u64 = ((version & 0xF) << 60) | ((channel & 0xFFF) << 48) | ((length & 0xFFFF) << 32) | tag
    return u64 - (1 << 64) if u64 >= (1 << 63) else u64


def _oracle_verify_packet(header: int, words: list[int]) -> tuple[int, int] | None:
    u64 = header & 0xFFFFFFFFFFFFFFFF
    version = (u64 >> 60) & 0xF
    channel = (u64 >> 48) & 0xFFF
    decl_len = (u64 >> 32) & 0xFFFF
    stored_tag = u64 & MASK32
    expected_tag = (~_fnv1a_32_words(words)) & MASK32
    if version != 11 or decl_len != len(words) or stored_tag != expected_tag:
        return None
    return (channel, (channel << 16) | decl_len)


def _oracle_kv_query(lines: list[str], metric: str) -> tuple[int, int, int] | None:
    vals: list[int] = []
    for line in lines:
        tokens = [t for t in line.split(" ") if t]
        if not tokens:
            continue
        kv: dict[str, str] = {}
        malformed = False
        for tok in tokens:
            eq = tok.find("=")
            if eq <= 0:
                malformed = True
                break
            kv[tok[:eq]] = tok[eq + 1:]
        if malformed or kv.get("status") != "ok" or metric not in kv:
            continue
        parsed = _strict_int(kv[metric])
        if parsed is not None:
            vals.append(parsed)
    if not vals:
        return None
    vals.sort()
    n = len(vals)
    return (n, vals[0], vals[(n - 1) // 2])


def _oracle_critical_path(durations: list[tuple[int, int]], edges: list[Edge]) -> tuple[int, int] | None:
    if not durations:
        return None if edges else (0, 0)
    costs: dict[int, int] = {}
    for tid, cost in durations:
        if tid in costs:
            return None
        costs[tid] = cost
    preds: dict[int, list[int]] = {tid: [] for tid in costs}
    for e in edges:
        if e.from_id not in costs or e.to_id not in costs:
            return None
        preds[e.to_id].append(e.from_id)

    state: dict[int, int] = {}  # 1 = visiting, 2 = done
    finish: dict[int, int] = {}

    def dfs(v: int) -> int | None:
        st = state.get(v, 0)
        if st == 1:
            return None
        if st == 2:
            return finish[v]
        state[v] = 1
        best_pred = 0
        for u in preds[v]:
            fu = dfs(u)
            if fu is None:
                return None
            if fu > best_pred:
                best_pred = fu
        state[v] = 2
        finish[v] = costs[v] + best_pred
        return finish[v]

    best_time = -1
    best_id = 0
    for tid in sorted(costs):
        f = dfs(tid)
        if f is None:
            return None
        if f > best_time:
            best_time = f
            best_id = tid
    return (best_time, best_id)


_VALID_HDR_EMPTY = make_packet_header(11, 7, 0, [])
_VALID_HDR_3 = make_packet_header(11, 0xABC, 3, [10, 20, -1])
_BAD_VER_HDR = make_packet_header(5, 7, 0, [])
_BAD_LEN_HDR = make_packet_header(11, 7, 2, [10])
_BAD_TAG_HDR = _VALID_HDR_3 ^ 1

HIDDEN: dict[str, list[Case]] = {
    "E21_lcg_orbit": [
        ((1, 0, 1), 0),
        ((0, 10, 1), 0),
        ((0, 10, 0), 10),
        ((1, 200000, 15), _oracle_lcg_orbit(1, 200000, 15)),
        ((-1, 25, 3), _oracle_lcg_orbit(-1, 25, 3)),
        ((42, -1, 1), ValueError),
        ((42, 5, -1), ValueError),
        ((42, 5, 4294967296), ValueError),
    ],
    "E22_vm_eval": [
        (([],), 0),
        ((["set -7", "div 2"],), -3),
        ((["set 7", "div -2"],), -3),
        ((["set -7", "div -2"],), 3),
        ((["set 10", "swap", "set 25", "add_reg", "neg"],), -35),
        ((["set 9", "halt", "bogus_after_halt"],), 9),
        ((["set 5", "div 0"],), None),
        ((["set +5"],), None),
        ((["set  5"],), None),
        ((["unknown 1"],), None),
    ],
    "E23_parse_endpoint": [
        (("api.local:08080@0.25",), (True, "api.local:8080@0.25")),
        (("db-1.internal:443@60",), (True, "db-1.internal:443@60")),
        (("missing_at:80",), (False, "ERR_FMT")),
        (("a:80:81@1.0",), (False, "ERR_FMT")),
        ((":99999@bad",), (False, "ERR_HOST")),
        (("-bad.host:99999@bad",), (False, "ERR_HOST")),
        (("bad_underscore:80@1.0",), (False, "ERR_HOST")),
        (("ok.host:0@bad",), (False, "ERR_PORT")),
        (("ok.host:65536@bad",), (False, "ERR_PORT")),
        (("ok.host:+80@1.0",), (False, "ERR_PORT")),
        (("ok.host:80@0.0",), (False, "ERR_TIMEOUT")),
        (("ok.host:80@60.5",), (False, "ERR_TIMEOUT")),
        (("ok.host:80@+1.5",), (False, "ERR_TIMEOUT")),
        (("ok.host:80@nan",), (False, "ERR_TIMEOUT")),
        (("ok.host:80@ 1.0",), (False, "ERR_TIMEOUT")),
    ],
    "E24_inventory_sync": [
        (([], []), {}),
        (([("a", 5), ("b", 3), ("a", 2)], [("a", -7), ("b", -1), ("c", 4), ("c", -5), ("d", 9)]), {"b": 2, "d": 9}),
        (([("x", 1)], [("x", -10), ("x", 6)]), {"x": 6}),
        (([("", 5)], []), ValueError),
        (([("a", 0)], []), ValueError),
        (([("a", -2)], []), ValueError),
        (([("a", 5)], [("", 1)]), ValueError),
    ],
    "E25_route_matrix": [
        (([], 0), []),
        (([Hop("b", "a", 10), Hop("a", "b", 5), Hop("a", "a", 999), Hop("b", "a", 15)], 15), ["b->a:25"]),
        (([Hop("svc", "db", 0)], 0), ["svc->db:0"]),
        (([], -1), ValueError),
        (([Hop("a", "b", -5)], 0), ValueError),
    ],
    "E26_leaderboard": [
        (([], 3), []),
        (([Trial("a", 1, 9.0)], 0), []),
        (
            (
                [
                    Trial("z_tie_neg_zero", 1, -0.0),
                    Trial("a_tie_pos_zero", 1, 0.0),
                    Trial("top_tier1", 1, 2.5),
                    Trial("tier0", 0, -5.0),
                ],
                4,
            ),
            ["tier0", "top_tier1", "z_tie_neg_zero", "a_tie_pos_zero"],
        ),
        (([], -1), ValueError),
        (([Trial("a", 1, 1.0)], -2), ValueError),
    ],
    "E27_first_breach": [
        (([], [], 0), None),
        (([10, 15, 25], [10, 10, 10], 5), (2, 15)),
        (([10, 15, 999], [10, 15], 0), None),
        (([10, 20], [10, 15, -999], 4), (1, 5)),
        (([], [], -1), ValueError),
        (([1], [1], -5), ValueError),
    ],
    "E28_verify_packet": [
        ((_VALID_HDR_EMPTY, []), (7, (7 << 16) | 0)),
        ((_VALID_HDR_3, [10, 20, -1]), (0xABC, (0xABC << 16) | 3)),
        ((_BAD_VER_HDR, []), None),
        ((_BAD_LEN_HDR, [10]), None),
        ((_BAD_TAG_HDR, [10, 20, -1]), None),
    ],
    "E29_kv_query": [
        (([], "lat"), None),
        (
            (
                [
                    "status=ok lat=30",
                    "  lat=bad   status=ok  lat=10 ",
                    "status=ok lat=20 status=err",
                    "broken_token status=ok lat=5",
                    "=10 status=ok lat=5",
                    "status=ok tag=a=b lat=40",
                    "status=ok lat=+5",
                ],
                "lat",
            ),
            (3, 10, 30),
        ),
        ((["status=ok x=-10", "status=ok x=-20", "status=ok x=-5", "status=ok x=0"], "x"), (4, -20, -10)),
        (([], ""), ValueError),
        ((["status=ok lat=1"], ""), ValueError),
    ],
    "E30_critical_path": [
        (([], []), (0, 0)),
        (([], [Edge(1, 2)]), None),
        (([(1, 5), (1, 5)], []), None),
        (([(1, 5)], [Edge(1, 99)]), None),
        (([(1, 5)], [Edge(1, 1)]), None),
        (([(1, 5), (2, 6), (3, 7)], [Edge(1, 2), Edge(2, 3), Edge(3, 1)]), None),
        (([(10, 5), (2, 5)], []), (5, 2)),
        (
            ([(1, 4), (2, 6), (3, 5), (4, 3)], [Edge(1, 3), Edge(1, 3), Edge(2, 3), Edge(3, 4)]),
            (14, 4),
        ),
        (([(1, 0)], []), ValueError),
        (([(1, 5), (2, -3)], []), ValueError),
    ],
}

SEED = 505
SAMPLES = 20


def static_cases() -> dict[str, list[Case]]:
    """Extend fixed boundary cases with 20 deterministic seeded vectors per task."""
    rng = random.Random(SEED)
    cases = {task: rows.copy() for task, rows in HIDDEN.items()}
    for _ in range(SAMPLES):
        # E21
        seed = rng.randint(-100000, 100000)
        steps = rng.randint(0, 60)
        mask = rng.choice([0, 1, 3, 7, 15, 255])
        cases["E21_lcg_orbit"].append(((seed, steps, mask), _oracle_lcg_orbit(seed, steps, mask)))

        # E22
        prog: list[str] = []
        for _ in range(rng.randrange(10)):
            kind = rng.choice(["set", "add", "sub", "mul", "div", "neg", "swap", "add_reg", "halt", "bad"])
            if kind in ("neg", "swap", "add_reg", "halt"):
                prog.append(kind)
            elif kind == "bad":
                prog.append(rng.choice(["", "div 0", "set +3", "nop", "add  1"]))
            else:
                v = rng.randint(-9, 9)
                prog.append(f"{kind} {v}")
        cases["E22_vm_eval"].append(((prog,), _oracle_vm_eval(prog)))

        # E23
        host = rng.choice(["api.dev", "svc-1", "", ".bad", "bad-", "bad_host"])
        port = rng.choice(["80", "443", "65535", "0", "70000", "+80", "abc"])
        tout = rng.choice(["0.5", "12.25", "60", "0.0", "61.0", "+1.0", "nan"])
        spec = rng.choice([f"{host}:{port}@{tout}", f"{host}:{port}", f"{host}@{tout}"])
        cases["E23_parse_endpoint"].append(((spec,), _oracle_parse_endpoint(spec)))

        # E24
        init = [(rng.choice(["a", "b", "c", "d"]), rng.randint(1, 20)) for _ in range(rng.randrange(6))]
        deltas = [(rng.choice(["a", "b", "c", "d", "e"]), rng.randint(-15, 15)) for _ in range(rng.randrange(8))]
        cases["E24_inventory_sync"].append(((init, deltas), _oracle_inventory_sync(init, deltas)))

        # E25
        nodes = ["gw", "auth", "db", "cache"]
        hops = [Hop(rng.choice(nodes), rng.choice(nodes), rng.randint(0, 50)) for _ in range(rng.randrange(10))]
        min_b = rng.randint(0, 60)
        cases["E25_route_matrix"].append(((hops, min_b), _oracle_route_matrix(hops, min_b)))

        # E26
        trials = [
            Trial(f"t{i}", rng.randint(0, 3), rng.choice([-2.5, -0.0, 0.0, 1.25, 1.25, 5.0]))
            for i in range(rng.randrange(9))
        ]
        top_k = rng.randint(0, 6)
        cases["E26_leaderboard"].append(((trials, top_k), _oracle_leaderboard(trials, top_k)))

        # E27
        act = [rng.randint(-20, 30) for _ in range(rng.randrange(8))]
        lim = [rng.randint(-20, 30) for _ in range(rng.randrange(8))]
        over = rng.randint(0, 12)
        cases["E27_first_breach"].append(((act, lim, over), _oracle_first_breach(act, lim, over)))

        # E28
        words = [rng.randint(-50000, 50000) for _ in range(rng.randrange(7))]
        ch = rng.randint(0, 4095)
        ver = rng.choice([11, 11, 11, 3])
        decl_l = len(words) if rng.random() < 0.8 else len(words) + 1
        hdr = make_packet_header(ver, ch, decl_l, words)
        if rng.random() < 0.2:
            hdr ^= 1 << rng.randint(0, 31)
        cases["E28_verify_packet"].append(((hdr, words), _oracle_verify_packet(hdr, words)))

        # E29
        lines = []
        for _ in range(rng.randrange(8)):
            parts = []
            for _ in range(rng.randrange(5)):
                parts.append(
                    rng.choice([
                        "status=ok", "status=err", "ms=10", "ms=-4", "ms=25",
                        "ms=bad", "tag=x=y", "broken", "",
                    ])
                )
            lines.append(" ".join(parts))
        cases["E29_kv_query"].append(((lines, "ms"), _oracle_kv_query(lines, "ms")))

        # E30
        num_v = rng.randrange(7)
        tids = rng.sample(range(1, 20), num_v)
        durs = [(tid, rng.randint(1, 15)) for tid in tids]
        edges: list[Edge] = []
        for i in range(num_v):
            for j in range(i + 1, num_v):
                if rng.random() < 0.35:
                    edges.append(Edge(tids[i], tids[j]))
        if num_v >= 2 and rng.random() < 0.2:
            # Inject an occasional back-edge cycle
            edges.append(Edge(tids[-1], tids[0]))
        cases["E30_critical_path"].append(((durs, edges), _oracle_critical_path(durs, edges)))

    return cases


def _split_top_level(text: str, sep: str = ",") -> list[str]:
    out: list[str] = []
    depth = 0
    start = 0
    for i, ch in enumerate(text):
        if ch in "<([":
            depth += 1
        elif ch in ">)]":
            depth -= 1
        elif ch == sep and depth == 0:
            out.append(text[start:i].strip())
            start = i + 1
    tail = text[start:].strip()
    if tail:
        out.append(tail)
    return out


def _strip_cvref(cpp_type: str) -> str:
    t = cpp_type.strip()
    if t.startswith("const "):
        t = t[6:].strip()
    if t.endswith("&"):
        t = t[:-1].strip()
    return t


def cpp_typed_value(value: Any, cpp_type: str) -> str:
    t = _strip_cvref(cpp_type)
    if t.startswith("std::optional<") and t.endswith(">"):
        inner = t[len("std::optional<"):-1].strip()
        if value is None:
            return f"{t}{{std::nullopt}}"
        return f"{t}{{{cpp_typed_value(value, inner)}}}"
    if t.startswith("std::vector<") and t.endswith(">"):
        inner = t[len("std::vector<"):-1].strip()
        return f"{t}{{" + ", ".join(cpp_typed_value(v, inner) for v in value) + "}"
    if t.startswith("std::map<") and t.endswith(">"):
        k_t, v_t = _split_top_level(t[len("std::map<"):-1])
        entries = [f"{{{cpp_typed_value(k, k_t)}, {cpp_typed_value(v, v_t)}}}" for k, v in value.items()]
        return f"{t}{{" + ", ".join(entries) + "}"
    if t.startswith("std::tuple<") and t.endswith(">"):
        elem_types = _split_top_level(t[len("std::tuple<"):-1])
        return f"{t}{{" + ", ".join(cpp_typed_value(v, et) for v, et in zip(value, elem_types)) + "}"
    if t == "bool":
        return "true" if value else "false"
    if t == "std::int64_t":
        literal = "(-9223372036854775807LL-1)" if value == MIN_INT else f"{value}LL"
        return f"std::int64_t{{{literal}}}"
    if t == "double":
        return f"double{{{repr(float(value))}}}"
    if t == "std::string":
        raw = value if isinstance(value, bytes) else str(value).encode("utf-8")
        escaped = "".join(f"\\{b:03o}" for b in raw)
        return f'std::string("{escaped}", {len(raw)})'
    # Named aggregate struct (Hop, Trial, Edge)
    field_exprs: list[str] = []
    for fval in value:
        if isinstance(fval, bool):
            field_exprs.append(cpp_typed_value(fval, "bool"))
        elif isinstance(fval, int):
            field_exprs.append(cpp_typed_value(fval, "std::int64_t"))
        elif isinstance(fval, float):
            field_exprs.append(cpp_typed_value(fval, "double"))
        elif isinstance(fval, (str, bytes)):
            field_exprs.append(cpp_typed_value(fval, "std::string"))
        else:
            raise TypeError(f"Unsupported struct field value: {fval!r}")
    return f"{t}{{" + ", ".join(field_exprs) + "}"


def cpp_tests(task_id: str, signature: str, cases: list[Case]) -> str:
    """Emit a zero-warning C++20 verification harness for both CAI and native C++20."""
    name = task_id.split("_", 1)[1]
    result_type, rest = signature.split(f" {name}(", 1)
    result_type = result_type.strip()
    params_raw = rest.rsplit(")", 1)[0]
    param_types: list[str] = []
    for p in _split_top_level(params_raw):
        # Strip trailing parameter identifier from e.g. "const std::vector<Hop>& hops"
        idx = len(p) - 1
        while idx >= 0 and (p[idx].isalnum() or p[idx] == "_"):
            idx -= 1
        param_types.append(p[:idx + 1].strip())

    rows = [
        "#include <cmath>",
        "#include <cstdint>",
        "#include <map>",
        "#include <optional>",
        "#include <stdexcept>",
        "#include <string>",
        "#include <tuple>",
        "#include <typeinfo>",
        "#include <vector>",
        f"using RequiredSignature = {result_type}({params_raw});",
        "int main() {",
        f"    RequiredSignature* candidate = &{name};",
    ]
    for args, expected in cases:
        arg_exprs = [cpp_typed_value(a, pt) for a, pt in zip(args, param_types)]
        call = "candidate(" + ", ".join(arg_exprs) + ")"
        if expected is ValueError or expected is RuntimeError:
            exc = "std::invalid_argument" if expected is ValueError else "std::logic_error"
            rows.extend([
                f"    try {{ (void){call}; return 1; }}",
                f"    catch (const std::exception& e) {{ if (typeid(e) != typeid({exc})) return 1; }}",
            ])
        else:
            rows.append(f"    if ({call} != {cpp_typed_value(expected, result_type)}) return 1;")
    return "\n".join([*rows, "    return 0;", "}"])
