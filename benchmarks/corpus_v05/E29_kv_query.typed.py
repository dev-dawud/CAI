def kv_query(lines: list[str], metric: str) -> tuple[int, int, int] | None:
    if not metric:
        raise ValueError("empty metric")
    vals: list[int] = []
    for line in lines:
        toks = [t for t in line.split(" ") if t]
        if not toks:
            continue
        kvs: dict[str, str] = {}
        bad = False
        for tok in toks:
            eq = tok.find("=")
            if eq <= 0:
                bad = True
                break
            kvs[tok[:eq]] = tok[eq + 1:]
        if bad or kvs.get("status") != "ok" or metric not in kvs:
            continue
        s = kvs[metric]
        d = s[1:] if s.startswith("-") else s
        if d and d.isascii() and d.isdigit():
            v = int(s)
            if -(2**63) <= v < 2**63:
                vals.append(v)
    if not vals:
        return None
    vals.sort()
    n = len(vals)
    mn, med = vals[0], vals[(n - 1) // 2]
    if n < 1 or mn > med:
        raise RuntimeError("invalid summary")
    return n, mn, med

assert kv_query(["status=ok ms=30","ms=bad status=ok ms=10","bad status=ok ms=5"], "ms") == (2, 10, 10)
assert kv_query(["status=err ms=10"], "ms") is None
