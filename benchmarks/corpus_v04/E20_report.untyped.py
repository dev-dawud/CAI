from collections import namedtuple

Meter = namedtuple("Meter", "name value")

def report(xs):
    parts = []
    changed = 0
    for m in xs:
        v = min(100, max(0, m.value))
        if not 0 <= v <= 100:
            raise RuntimeError("outside interval")
        changed += v != m.value
        parts.append(f"{m.name}={v}")
    return "|".join(parts), changed

assert report([]) == ("",0)
assert report([Meter("x",-1), Meter("y",20)]) == ("x=0|y=20",1)
assert report([Meter("p",200)]) == ("p=100",1)
