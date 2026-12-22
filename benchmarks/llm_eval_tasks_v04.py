"""Domain evaluation tasks E11-E20. Only the offline mock loader reads corpus_v04."""

from __future__ import annotations

from dataclasses import replace

from benchmarks.domain_cases import HIDDEN, cpp_tests
from benchmarks.llm_eval_tasks import EvalTask
from benchmarks.suites import CORPORA, strip_tests_cai, strip_tests_cpp


def task(task_id: str, title: str, description: str, cai: str, cpp: str, records: str = "") -> EvalTask:
    return EvalTask(
        task_id=task_id, title=title, description=description, precondition_note="",
        cai_signature=cai, cpp_signature=(records + "\n" + cpp).strip(),
        hidden_test_cpp_main=cpp_tests(task_id, cpp, HIDDEN[task_id]),
        mock_cai_turns=(), mock_cpp_turns=(),
    )


EVAL_TASKS = (
    task(
        "E11_paid_total", "Paid invoice total",
        "Sum units times cents for paid lines only. The empty total is zero. Require nonnegative "
        "units and cents on every line, including unpaid lines. Ensure a nonnegative result. "
        "Products and totals fit signed 64-bit integers. Use a filtering and summing pipeline in CAI.",
        "type Line = { units:int, cents:int, paid:bool }\nfn paid_total(xs:[Line])int",
        "std::int64_t paid_total(const std::vector<Line>& xs)",
        "struct Line { std::int64_t units, cents; bool paid; };",
    ),
    task(
        "E12_departures", "Network route departures",
        "Count adjacent transitions from home to a different route. Compare all fields by value, "
        "including the nested host name, port and TLS flag. Use equality and inequality on routes. "
        "Zero or one route yields zero.",
        "type Host = { name:str, port:int }\ntype Route = { target:Host, tls:bool }\n"
        "fn departures(xs:[Route],home:Route)int",
        "std::int64_t departures(const std::vector<Route>& xs, const Route& home)",
        "struct Host { std::string name; std::int64_t port; bool operator==(const Host&) const = default; };\n"
        "struct Route { Host target; bool tls; bool operator==(const Route&) const = default; };",
    ),
    task(
        "E13_cashflow", "Cashflow summary",
        "Starting at zero, apply signed transactions in order. Return (final balance, lowest running "
        "balance), including the initial zero in the minimum. Use one pass with two running values "
        "(a tuple fold in CAI). All balances fit signed 64-bit integers.",
        "fn cashflow(deltas:[int])(int,int)",
        "std::tuple<std::int64_t,std::int64_t> cashflow(const std::vector<std::int64_t>& deltas)",
    ),
    task(
        "E14_visible", "Visible map cell",
        "p is (cell, enabled). box is ((left, right), (top, bottom)). Return true exactly when "
        "enabled and left <= x < right and top <= y < bottom. Empty intervals contain no points.",
        "type Cell = { x:int, y:int }\nfn visible(p:(Cell,bool),box:((int,int),(int,int)))bool",
        "bool visible(const std::tuple<Cell,bool>& p, const std::tuple<std::tuple<std::int64_t,std::int64_t>,"
        "std::tuple<std::int64_t,std::int64_t>>& box)",
        "struct Cell { std::int64_t x, y; };",
    ),
    task(
        "E15_error_text", "Error log extraction",
        'Split s on non-overlapping "||" from left to right. Keep only records beginning exactly '
        'with "ERR:". Remove that prefix, then keep payloads containing needle (case-sensitive). '
        'Join them in order with commas, preserving empty matches. An empty needle matches every '
        'payload. No matches yields "". All strings are length-based and binary-safe, including '
        'embedded NUL bytes in the records and needle.',
        "fn error_text(s:str,needle:str)str",
        "std::string error_text(const std::string& s, const std::string& needle)",
    ),
    task(
        "E16_reading", "Telemetry formatting",
        'Return "id/value/status" with a signed decimal integer ID. The finite value is a multiple '
        'of 0.25 in [-100,100]. Use the shortest decimal without trailing .0 (3.0 -> "3", '
        '3.5 -> "3.5"). Normalize -0.0 to "0". Use lowercase "true"/"false".',
        "fn reading(id:int,v:float,ok:bool)str",
        "std::string reading(std::int64_t id, double v, bool ok)",
    ),
    task(
        "E17_amplitude", "Normalized signal amplitude",
        "Return the square root of finite power using std::sqrt from <cmath> (an extern with req "
        "and ens in CAI). The only precondition is power >= 0.0 (std::invalid_argument on failure). "
        "The postcondition on the computed square-root result is 0.0 <= result <= 1.0 "
        "(std::logic_error on failure). A power above one must fail the postcondition.",
        "fn amplitude(power:float)float",
        "double amplitude(double power)",
    ),
    task(
        "E18_clip", "Sensor clipping",
        "Clamp every reading to the inclusive interval [lo,hi] in input order using std::clamp "
        "from <algorithm>. lo > hi must throw std::invalid_argument even when xs is empty. "
        "Validate bounds before clamping and ensure each result lies inside the interval. "
        "In CAI give the extern both req and ens and enforce the public precondition too.",
        "fn clip(xs:[int],lo:int,hi:int)[int]",
        "std::vector<std::int64_t> clip(const std::vector<std::int64_t>& xs, std::int64_t lo, std::int64_t hi)",
    ),
    task(
        "E19_nearby", "Nearby location summary",
        "Select points at Euclidean distance <= radius from (0,0). Use overflow-safe std::hypot "
        "from <cmath> for large finite coordinates (extern in CAI). All inputs are finite. "
        "radius < 0.0 must throw std::invalid_argument even on empty input. Return (count, "
        'comma-joined tags), preserving order, duplicates and empty tags. No matches yields (0,"").',
        "type Fix = { tag:str, x:float, y:float }\nfn nearby(xs:[Fix],radius:float)(int,str)",
        "std::tuple<std::int64_t,std::string> nearby(const std::vector<Fix>& xs, double radius)",
        "struct Fix { std::string tag; double x, y; };",
    ),
    task(
        "E20_report", "Meter audit report",
        "Clamp each signed reading to [0,100] using std::clamp from <algorithm> (a contracted extern "
        "in CAI). Ensure each clamped value is in range. Format each entry as name=value in decimal "
        'and join with "|" in order, preserving empty and duplicate names. Return (text, number '
        'of changed readings). Empty input yields ("",0).',
        "type Meter = { name:str, value:int }\nfn report(xs:[Meter])(str,int)",
        "std::tuple<std::string,std::int64_t> report(const std::vector<Meter>& xs)",
        "struct Meter { std::string name; std::int64_t value; };",
    ),
)


def with_mock_turns(item: EvalTask) -> EvalTask:
    """Reuse the checked implementations only for offline fixture answers."""
    base = CORPORA["v04"] / item.task_id
    cai = strip_tests_cai(base.with_suffix(".cai").read_text(encoding="utf-8"))
    cpp = strip_tests_cpp(base.with_suffix(".cpp").read_text(encoding="utf-8"))
    # Alternate one-shot examples with a real diagnostic or a behavioral repair.
    incorrect = {
        "E11_paid_total": ("_.paid", "!_.paid", "if (line.paid)", "if (!line.paid)"),
        "E13_cashflow": ("acc.1 then", "acc.2 then", "std::min", "std::max"),
        "E15_error_text": ("contains(_,needle)", "true", " != field.npos", " == field.npos"),
        "E17_amplitude": ("_ <= 1.0", "_ <= 2.0", "result > 1", "result > 2"),
        "E18_clip": ("req lo <= hi\n  =", "\n  =", "if (lo > hi)", "if (!xs.empty() && lo > hi)"),
        "E20_report": ("_.1 != _.2", "_.1 == _.2", "v != m.value", "v == m.value"),
    }
    if item.task_id not in incorrect:
        return replace(item, mock_cai_turns=(cai,), mock_cpp_turns=(cpp,))
    old_cai, new_cai, old_cpp, new_cpp = incorrect[item.task_id]
    if old_cai not in cai or old_cpp not in cpp:
        raise ValueError(f"Stale mock fixture for {item.task_id}")
    return replace(item, mock_cai_turns=(cai.replace(old_cai, new_cai), cai),
                   mock_cpp_turns=(cpp.replace(old_cpp, new_cpp), cpp))
