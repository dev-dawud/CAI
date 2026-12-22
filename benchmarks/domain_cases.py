"""Shared black-box domain cases. No reference module is imported into a live prompt."""

from __future__ import annotations

import math
import random
from collections import namedtuple
from itertools import accumulate
from typing import Any

Line = namedtuple("Line", "units cents paid")
Host = namedtuple("Host", "name port")
Route = namedtuple("Route", "target tls")
Cell = namedtuple("Cell", "x y")
Fix = namedtuple("Fix", "tag x y")
Meter = namedtuple("Meter", "name value")

A = Route(Host("a", 80), False)
B = Route(Host("a", 81), False)
C = Route(Host("a", 80), True)
D = Route(Host("b", 80), False)
BOX = ((0, 5), (-2, 3))
MIN_INT, MAX_INT = -(2**63), 2**63 - 1
# Each case consists of the positional arguments and a value or an exact exception class.
Case = tuple[tuple, Any]
HIDDEN: dict[str, list[Case]] = {
    "E11_paid_total": [
        (([],), 0),
        (([Line(2, 125, True), Line(8, 40, False), Line(3, 50, True)],), 400),
        (([Line(1, 10, True), Line(-1, 6, False)],), ValueError),
        (([Line(1, -6, True)],), ValueError),
        (([Line(100000, 100000, True)],), 10000000000),
    ],
    "E12_departures": [
        (([], A), 0), (([A, A, A], A), 0), (([B, A], A), 0),
        (([A, A, B, C, A, C, A, D], A), 3),
        (([A, Route(Host("a", 80), False), C], A), 1),
    ],
    "E13_cashflow": [
        (([],), (0, 0)), (([3, 4],), (7, 0)), (([-5, 8, -7],), (-4, -5)),
        (([2, -7, 4],), (-1, -5)), (([-5000000000, 6000000000],), (1000000000, -5000000000)),
    ],
    "E14_visible": [
        (((Cell(0, -2), True), BOX), True), (((Cell(4, 2), True), BOX), True),
        (((Cell(5, 0), True), BOX), False), (((Cell(4, 3), True), BOX), False),
        (((Cell(1, 1), False), BOX), False), (((Cell(0, 0), True), ((0, 0), (-1, 1))), False),
        (((Cell(-1, 2), True), BOX), False), (((Cell(0, -3), True), BOX), False),
    ],
    "E15_error_text": [
        ((b"", b""), b""), ((b"ERR:a||INFO:b||ERR:c", b""), b"a,c"),
        ((b"||ERR:a||||ERR:||ERR:b||", b""), b"a,,b"),
        ((b"ERR:disk||ERR:network", b"net"), b"network"),
        ((b"ERR:a\0b||ERR:b\0x||ERR:d", b"\0"), b"a\0b,b\0x"),
        ((b"ERR:\0\xff||ERR:\0\xfe", b"\0\xff"), b"\0\xff"),
        ((b"ER||XERR:z||err:c||ERR:a", b"ERR"), b""),
        ((b"ERR:||ERR:||ERR:", b""), b",,"),
    ],
    "E16_reading": [
        ((7, -0.0, True), "7/0/true"), ((-2, 3.5, False), "-2/3.5/false"),
        ((4294967296, 3.0, True), "4294967296/3/true"), ((0, -12.25, False), "0/-12.25/false"),
    ],
    "E17_amplitude": [
        ((0.0,), 0.0), ((0.25,), 0.5), ((1.0,), 1.0), ((0.5,), math.sqrt(0.5)),
        ((-1.0,), ValueError), ((4.0,), RuntimeError),
    ],
    "E18_clip": [
        (([-9, 0, 9], -2, 5), [-2, 0, 5]), (([1, 2, 3], 4, 4), [4, 4, 4]),
        (([], 0, 10), []), (([], 10, 0), ValueError), (([5], 5, -1), ValueError),
        (([MIN_INT, MAX_INT], -5000000000, 5000000000), [-5000000000, 5000000000]),
    ],
    "E19_nearby": [
        (([], 5.0), (0, "")), (([], -0.5), ValueError),
        (([Fix("A", 3.0, 4.0), Fix("B", 6.0, 0.0), Fix("A", 0.0, 0.0)], 5.0), (2, "A,A")),
        (([Fix("", 0.0, 0.0), Fix("B", 0.0, 0.0)], 0.0), (2, ",B")),
        (([Fix("far", 1e200, 1e200), Fix("in", 1e200, 0.0)], 1.2e200), (1, "in")),
    ],
    "E20_report": [
        (([],), ("", 0)), (([Meter("a", -7), Meter("b", 80), Meter("a", 120)],), ("a=0|b=80|a=100", 2)),
        (([Meter("x", 0), Meter("y", 100)],), ("x=0|y=100", 0)),
        (([Meter("", MIN_INT), Meter("X", MAX_INT)],), ("=0|X=100", 2)),
    ],
}

SEED = 404
SAMPLES = 20


def static_cases() -> dict[str, list[Case]]:
    """Extend the fixed cases with the same seeded vectors for all four languages."""
    rng = random.Random(SEED)
    cases = {task: rows.copy() for task, rows in HIDDEN.items()}
    for _ in range(SAMPLES):
        n = rng.randrange(9)
        lines = [Line(rng.randrange(50), rng.randrange(1000), rng.choice([True, False])) for _ in range(n)]
        cases["E11_paid_total"].append(((lines,), sum(x.units * x.cents for x in lines if x.paid)))
        routes = rng.choices([A, B, C, D], k=n)
        home = rng.choice([A, B, C, D])
        departures = sum(routes[i-1] == home != routes[i] for i in range(1, n))
        cases["E12_departures"].append(((routes, home), departures))
        xs = [rng.randint(-300, 300) for _ in range(n)]
        cases["E13_cashflow"].append(((xs,), (sum(xs), min(accumulate(xs, initial=0)))))
        point, enabled = Cell(rng.randint(-2, 6), rng.randint(-4, 4)), rng.choice([True, False])
        inside = enabled and point.x in range(5) and point.y in range(-2, 3)
        cases["E14_visible"].append((((point, enabled), BOX), inside))
        fields = rng.choices([b"ERR:", b"ERR:io", b"", b"E", b"ok", b"ERR:io\0err"], k=n)
        needle = rng.choice([b"", b"io", b"\0", b"ERR:"])
        payloads = [f.removeprefix(b"ERR:") for f in fields if f.startswith(b"ERR:")]
        cases["E15_error_text"].append(((b"||".join(fields), needle), b",".join(x for x in payloads if needle in x)))
        value = rng.randint(-400, 400) / 4
        decimal = str(value).removesuffix(".0")
        cases["E16_reading"].append(((n, value, enabled), f"{n}/{decimal}/{'true' if enabled else 'false'}"))
        power = rng.random()
        cases["E17_amplitude"].append(((power,), power**0.5))
        lo, hi = sorted((rng.randint(-200, 200), rng.randint(-200, 200)))
        cases["E18_clip"].append(((xs, lo, hi), [lo if x < lo else hi if x > hi else x for x in xs]))
        fixes = [Fix(str(i), float(rng.randint(-5, 5)), float(rng.randint(-5, 5))) for i in range(n)]
        tags = [p.tag for p in fixes if p.x**2 + p.y**2 <= 25]
        cases["E19_nearby"].append(((fixes, 5.0), (len(tags), ",".join(tags))))
        meters = [Meter(str(i), x) for i, x in enumerate(xs)]
        pairs = [f"{i}={0 if x < 0 else 100 if x > 100 else x}" for i, x in enumerate(xs)]
        cases["E20_report"].append(((meters,), ("|".join(pairs), sum(not 0 <= x <= 100 for x in xs))))
    return cases


def cpp_value(value: Any) -> str:
    if isinstance(value, bool):
        return "true" if value else "false"
    if isinstance(value, int):
        literal = "(-9223372036854775807LL-1)" if value == MIN_INT else f"{value}LL"
        return "std::int64_t{" + literal + "}"
    if isinstance(value, float):
        return repr(value)
    if isinstance(value, (bytes, str)):
        raw = value if isinstance(value, bytes) else value.encode()
        escaped = "".join(f"\\{b:03o}" for b in raw)
        return f'std::string("{escaped}", {len(raw)})'
    kind = type(value).__name__ if hasattr(value, "_fields") else "std::tuple" if isinstance(value, tuple) else ""
    return kind + "{" + ",".join(map(cpp_value, value)) + "}"


def cpp_tests(task_id: str, signature: str, cases: list[Case]) -> str:
    """Emit one harness for both native and transpiled code, independent of assert/NDEBUG."""
    name = task_id.split("_", 1)[1]
    result, params = signature.split(f" {name}(")
    rows = [
        "#include <cmath>", "#include <cstdint>", "#include <stdexcept>", "#include <tuple>",
        "#include <typeinfo>", "#include <vector>", "#include <string>",
        f"using RequiredSignature = {result}({params};", "int main() {",
        f"    RequiredSignature* candidate = &{name};",
    ]
    for args, expected in cases:
        call = "candidate(" + ", ".join(map(cpp_value, args)) + ")"
        if expected is ValueError or expected is RuntimeError:
            exc = "std::invalid_argument" if expected is ValueError else "std::logic_error"
            rows.extend([f"    try {{ (void){call}; return 1; }}",
                         f"    catch (const std::exception& e) {{ if (typeid(e) != typeid({exc})) return 1; }}"])
        elif isinstance(expected, float):
            rows.append(f"    if (!(std::abs({call} - {expected}) <= 1e-12)) return 1;")
        else:
            prefix = "std::vector<std::int64_t>" if isinstance(expected, list) else ""
            rows.append(f"    if ({call} != {prefix}{cpp_value(expected)}) return 1;")
    return "\n".join([*rows, "    return 0;", "}"])
