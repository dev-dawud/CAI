"""Systems & algebraic evaluation tasks E21-E30 (v05). Only offline --mock reads corpus_v05."""

from __future__ import annotations

from dataclasses import replace

from benchmarks.llm_eval_tasks import EvalTask
from benchmarks.suites import CORPORA, strip_tests_cai, strip_tests_cpp
from benchmarks.systems_cases import HIDDEN, cpp_tests


def task(task_id: str, title: str, description: str, cai: str, cpp: str, records: str = "") -> EvalTask:
    return EvalTask(
        task_id=task_id,
        title=title,
        description=description,
        precondition_note="",
        cai_signature=cai,
        cpp_signature=(records + "\n" + cpp).strip(),
        hidden_test_cpp_main=cpp_tests(task_id, cpp, HIDDEN[task_id]),
        mock_cai_turns=(),
        mock_cpp_turns=(),
    )


EVAL_TASKS = (
    task(
        "E21_lcg_orbit",
        "Xorshift32 orbit mask hits",
        "Require steps >= 0 and 0 <= mask <= 4294967295 (std::invalid_argument on failure). "
        "Ensure 0 <= result <= steps (std::logic_error on failure). Initialize 32-bit unsigned state "
        "s = seed & 4294967295 (note s == 0 stays 0 on every step). Perform steps transitions "
        "(1..steps; 0 steps returns 0 without testing initial s). Each step updates "
        "s = (s ^ ((s << 13) & 4294967295)) & 4294967295, then s = s ^ (s >> 17) (logical unsigned "
        "shift), then s = (s ^ ((s << 5) & 4294967295)) & 4294967295, and counts a hit when "
        "(s & mask) == mask. steps can reach 200000+ (use tail recursion in CAI for TCO).",
        "fn lcg_orbit(seed:int,steps:int,mask:int)int",
        "std::int64_t lcg_orbit(std::int64_t seed, std::int64_t steps, std::int64_t mask)",
    ),
    task(
        "E22_vm_eval",
        "Two-register bytecode VM",
        "Simulate a two-register machine starting with acc = 0 and reg = 0. Execute instructions in "
        'order: "neg" sets acc = -acc; "swap" swaps acc and reg; "add_reg" sets acc = acc + reg; '
        '"halt" immediately stops and returns acc (ignoring later strings); "set N", "add N", '
        '"sub N", "mul N", and "div N" split on a single ASCII space where N is a strict base-10 '
        "signed 64-bit integer (optional '-', no leading '+', no extra spaces). Division by 0 returns "
        "None/nullopt; non-zero division truncates toward zero (e.g. -7 / 2 == -3, 7 / -2 == -3). "
        "Any malformed instruction returns None/nullopt. Reaching the end returns acc. Valid register "
        "values stay within [-10^15, 10^15].",
        "fn vm_eval(instrs:[str])Option[int]",
        "std::optional<std::int64_t> vm_eval(const std::vector<std::string>& instrs)",
    ),
    task(
        "E23_parse_endpoint",
        "Fallible endpoint config parser",
        'Parse "<host>:<port>@<timeout>" and validate in strict priority order (returning the first '
        'failing error code): (1) "ERR_FMT" unless spec splits on "@" into exactly 2 parts and the '
        'left part splits on ":" into exactly 2 parts; (2) "ERR_HOST" unless host is non-empty, does '
        "not start or end with '.' or '-', and contains only ASCII [A-Za-z0-9.-]; (3) \"ERR_PORT\" "
        "unless port is a strict base-10 integer (no '+', no spaces) in 1..65535; (4) \"ERR_TIMEOUT\" "
        "unless timeout is a strict finite float per std::from_chars / parse_float (no '+', no "
        "spaces, no underscores, no NaN/Inf) with 0.0 < timeout <= 60.0. On failure return "
        '(false, code). On success return (true, "<host>:<normalized_decimal_port>@<raw_timeout_str>").',
        "fn parse_endpoint(spec:str)(bool,str)",
        "std::tuple<bool,std::string> parse_endpoint(const std::string& spec)",
    ),
    task(
        "E24_inventory_sync",
        "Warehouse SKU delta ledger",
        "Require every entry in initial to have non-empty sku != \"\" and positive quantity > 0, and "
        "every entry in deltas to have non-empty sku != \"\" (std::invalid_argument on failure, "
        "checked upfront even if the other list is empty). Sum initial quantities by SKU, then apply "
        "signed deltas in order (missing SKUs start at 0). Whenever a SKU's updated stock is <= 0, "
        "remove that SKU from the map so only SKUs with positive final stock remain. All quantities "
        "fit signed 64-bit integers.",
        "fn inventory_sync(initial:[(str,int)],deltas:[(str,int)]){str:int}",
        "std::map<std::string,std::int64_t> inventory_sync("
        "const std::vector<std::tuple<std::string,std::int64_t>>& initial, "
        "const std::vector<std::tuple<std::string,std::int64_t>>& deltas)",
    ),
    task(
        "E25_route_matrix",
        "Service traffic route matrix",
        "Require min_bytes >= 0 and bytes >= 0 on every Hop (std::invalid_argument on failure, even "
        "when hops is empty). Ignore self-loops where src == dst. Sum bytes for each distinct "
        "(src, dst) pair, keep pairs with total bytes >= min_bytes, and return strings formatted as "
        '"<src>-><dst>:<total>" sorted ascending by (src, dst) lexicographical byte order. Totals '
        "fit signed 64-bit integers.",
        "type Hop = { src:str, dst:str, bytes:int }\nfn route_matrix(hops:[Hop],min_bytes:int)[str]",
        "std::vector<std::string> route_matrix(const std::vector<Hop>& hops, std::int64_t min_bytes)",
        "struct Hop { std::string src, dst; std::int64_t bytes; };",
    ),
    task(
        "E26_leaderboard",
        "Stable multi-key trial ranking",
        "Require top_k >= 0 (std::invalid_argument on failure, even when xs is empty). All scores are "
        "finite floats. Rank trials by ascending tier, then descending score, preserving original "
        "input order on ties (including -0.0 and +0.0, which compare equal). Return the names of the "
        "first min(top_k, len(xs)) ranked trials.",
        "type Trial = { name:str, tier:int, score:float }\nfn leaderboard(xs:[Trial],top_k:int)[str]",
        "std::vector<std::string> leaderboard(const std::vector<Trial>& xs, std::int64_t top_k)",
        "struct Trial { std::string name; std::int64_t tier; double score; };",
    ),
    task(
        "E27_first_breach",
        "Dual-channel drift detector",
        "Require max_over >= 0 (std::invalid_argument on failure, even when lists are empty). Pair "
        "actual and limit elementwise up to min(len(actual), len(limit)), ignoring any extra trailing "
        "elements. Find the smallest 0-based index i where excess = actual[i] - limit[i] > max_over "
        "and return Some((i, excess)) / std::optional{(i, excess)}, or None / std::nullopt if none "
        "exceeds max_over. Differences fit signed 64-bit integers.",
        "fn first_breach(actual:[int],limit:[int],max_over:int)Option[(int,int)]",
        "std::optional<std::tuple<std::int64_t,std::int64_t>> first_breach("
        "const std::vector<std::int64_t>& actual, const std::vector<std::int64_t>& limit, "
        "std::int64_t max_over)",
    ),
    task(
        "E28_verify_packet",
        "64-bit packet header & FNV-1a verifier",
        "Interpret header via its 64-bit unsigned two's-complement bit pattern (valid headers have "
        "bit 63 set and are negative as signed int64_t; use logical unsigned right shifts): bits "
        "63..60 = version (4 bits), bits 59..48 = channel (12 bits), bits 47..32 = declared_len "
        "(16 bits), bits 31..0 = stored_tag (32 bits). Compute 32-bit FNV-1a over words starting at "
        "h = 2166136261: for each word w, let w32 = w & 4294967295 and update "
        "h = ((h ^ w32) * 16777619) & 4294967295. Let expected_tag = (~h) & 4294967295. Return "
        "Some((channel, (channel << 16) | declared_len)) when version == 11, declared_len == "
        "len(words), and stored_tag == expected_tag; otherwise return None / std::nullopt.",
        "fn verify_packet(header:int,words:[int])Option[(int,int)]",
        "std::optional<std::tuple<std::int64_t,std::int64_t>> verify_packet("
        "std::int64_t header, const std::vector<std::int64_t>& words)",
    ),
    task(
        "E29_kv_query",
        "Structured log metric query",
        'Require metric != "" (std::invalid_argument on failure, even on empty lines). Ensure any '
        "non-empty result (count, min_val, lower_median) satisfies count >= 1 and min_val <= "
        "lower_median (std::logic_error on failure). On each line, split by ASCII space ' ' and skip "
        'empty segments (blank lines are skipped). Split each non-empty token at its first "=" into '
        'key and value ("k=a=b" -> key "k", value "a=b"); if any non-empty token lacks "=" or has '
        "empty key, skip the entire line. Later duplicate keys on the same line overwrite earlier "
        'ones. Keep lines whose final "status" is "ok" and whose final metric value parses as a '
        "strict base-10 signed 64-bit integer (no '+', no spaces). Sort matched integers ascending; "
        "if empty return None / std::nullopt, else return (n, sorted[0], sorted[(n - 1) / 2]) using "
        "0-based integer index (n - 1) / 2.",
        "fn kv_query(lines:[str],metric:str)Option[(int,int,int)]",
        "std::optional<std::tuple<std::int64_t,std::int64_t,std::int64_t>> kv_query("
        "const std::vector<std::string>& lines, const std::string& metric)",
    ),
    task(
        "E30_critical_path",
        "Acyclic workflow critical path",
        "durations lists (task_id, cost) pairs; require cost > 0 for every entry "
        "(std::invalid_argument on failure, even when edges is empty). If durations is empty, return "
        "Some((0, 0)) when edges is empty and None / std::nullopt otherwise. Return None / "
        "std::nullopt if durations has duplicate task_ids, if any Edge(from_id, to_id) references an "
        "undeclared task_id, or if the directed graph contains any cycle (including self-loops; "
        "parallel duplicate edges are allowed). In a valid DAG, finish(v) = cost(v) + max({finish(u) "
        "| Edge(u, v) in edges}, default 0). Let max_finish be the maximum finish(v) over all tasks "
        "and bottleneck_task_id be the minimum task_id (standard signed '<') among tasks achieving "
        "max_finish. Return Some((max_finish, bottleneck_task_id)). Totals fit signed 64-bit integers.",
        "type Edge = { from_id:int, to_id:int }\n"
        "fn critical_path(durations:[(int,int)],edges:[Edge])Option[(int,int)]",
        "std::optional<std::tuple<std::int64_t,std::int64_t>> critical_path("
        "const std::vector<std::tuple<std::int64_t,std::int64_t>>& durations, "
        "const std::vector<Edge>& edges)",
        "struct Edge { std::int64_t from_id, to_id; };",
    ),
)


def with_mock_turns(item: EvalTask) -> EvalTask:
    """Populate deterministic 1-shot and 2-turn repair fixtures strictly for offline --mock."""
    base = CORPORA["v05"] / item.task_id
    cai = strip_tests_cai(base.with_suffix(".cai").read_text(encoding="utf-8"))
    cpp = strip_tests_cpp(base.with_suffix(".cpp").read_text(encoding="utf-8"))
    # Exercise real CAI v0.5 diagnostics (E_TYPE on '?', E_SYNTAX on m[k], E_MATCH, HIDDEN_TEST_FAIL)
    incorrect = {
        "E21_lcg_orbit": ("bit_and(s3,mask) == mask", "bit_and(s3,mask) != mask",
                          "(s & u_mask) == u_mask", "(s & u_mask) != u_mask"),
        "E23_parse_endpoint": ("check_host(hp.0)?;", "check_host(hp.0);",
                               "std::from_chars(", "std::from_chars_missing("),
        "E24_inventory_sync": ("get(acc,_.0)", "acc[_.0]",
                               "if (nxt <= 0)", "if (nxt < 0)"),
        "E27_first_breach": ("> max_over", ">= max_over",
                             "diff > max_over", "diff >= max_over"),
        "E29_kv_query": (", None => true", "",
                         "(n - 1) / 2", "n / 2"),
        "E30_critical_path": ("Visiting => None,", "Visiting => Some((memo,0)),",
                              "if (st == 1) return std::nullopt;", "if (st == 1) return 0;"),
    }
    if item.task_id not in incorrect:
        return replace(item, mock_cai_turns=(cai,), mock_cpp_turns=(cpp,))
    old_cai, new_cai, old_cpp, new_cpp = incorrect[item.task_id]
    if old_cai not in cai or old_cpp not in cpp:
        raise ValueError(f"Stale mock fixture for {item.task_id}")
    return replace(
        item,
        mock_cai_turns=(cai.replace(old_cai, new_cai, 1), cai),
        mock_cpp_turns=(cpp.replace(old_cpp, new_cpp, 1), cpp),
    )
