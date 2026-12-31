from typing import NamedTuple

class Hop(NamedTuple):
    src: str
    dst: str
    bytes: int

def route_matrix(hops: list[Hop], min_bytes: int) -> list[str]:
    if min_bytes < 0 or any(h.bytes < 0 for h in hops):
        raise ValueError("negative bytes")
    totals: dict[tuple[str, str], int] = {}
    for h in hops:
        if h.src != h.dst:
            k = (h.src, h.dst)
            totals[k] = totals.get(k, 0) + h.bytes
    return [f"{s}->{d}:{b}" for (s, d), b in sorted(totals.items()) if b >= min_bytes]

assert route_matrix([], 0) == []
assert route_matrix([Hop("b","a",10),Hop("a","b",5),Hop("a","a",50),Hop("b","a",8)], 10) == ["b->a:18"]
