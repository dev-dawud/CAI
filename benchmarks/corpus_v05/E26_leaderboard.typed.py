from typing import NamedTuple

class Trial(NamedTuple):
    name: str
    tier: int
    score: float

def leaderboard(xs: list[Trial], top_k: int) -> list[str]:
    if top_k < 0:
        raise ValueError("negative top_k")
    ranked = sorted(xs, key=lambda t: (t.tier, -t.score))
    return [t.name for t in ranked[:top_k]]

assert leaderboard([], 2) == []
assert leaderboard([Trial("b",1,-0.0),Trial("a",1,0.0),Trial("top",0,1.5)], 3) == ["top","b","a"]
