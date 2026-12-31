from typing import NamedTuple

class Edge(NamedTuple):
    from_id: int
    to_id: int

def critical_path(
    durations: list[tuple[int, int]], edges: list[Edge]
) -> tuple[int, int] | None:
    if any(c <= 0 for _, c in durations):
        raise ValueError("non-positive cost")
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
    state: dict[int, int] = {}
    fin: dict[int, int] = {}

    def dfs(v: int) -> int | None:
        st = state.get(v, 0)
        if st == 1:
            return None
        if st == 2:
            return fin[v]
        state[v] = 1
        best_p = 0
        for u in preds[v]:
            fu = dfs(u)
            if fu is None:
                return None
            if fu > best_p:
                best_p = fu
        state[v] = 2
        fin[v] = costs[v] + best_p
        return fin[v]

    best_f, best_id = -1, 0
    for tid in sorted(costs):
        f = dfs(tid)
        if f is None:
            return None
        if f > best_f:
            best_f, best_id = f, tid
    return best_f, best_id

assert critical_path([], []) == (0, 0)
assert critical_path([(1,4),(2,6),(3,5)], [Edge(1,3),Edge(2,3)]) == (11, 3)
assert critical_path([(1,4),(2,4)], [Edge(1,2),Edge(2,1)]) is None
