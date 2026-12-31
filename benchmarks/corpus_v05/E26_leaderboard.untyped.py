from collections import namedtuple

Trial = namedtuple("Trial", "name tier score")

def leaderboard(xs, top_k):
    if top_k < 0:
        raise ValueError("negative top_k")
    ranked = sorted(xs, key=lambda t: (t.tier, -t.score))
    return [t.name for t in ranked[:top_k]]

assert leaderboard([], 2) == []
assert leaderboard([Trial("b",1,-0.0),Trial("a",1,0.0),Trial("top",0,1.5)], 3) == ["top","b","a"]
