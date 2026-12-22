from typing import NamedTuple

class Line(NamedTuple):
    units: int
    cents: int
    paid: bool

def paid_total(xs: list[Line]) -> int:
    if any(x.units < 0 or x.cents < 0 for x in xs):
        raise ValueError("negative line")
    total = sum(x.units * x.cents for x in xs if x.paid)
    if total < 0:
        raise RuntimeError("negative total")
    return total

assert paid_total([]) == 0
assert paid_total([Line(3,80,True), Line(1,10,False)]) == 240
assert paid_total([Line(0,7,True)]) == 0
