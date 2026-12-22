from math import hypot
from typing import NamedTuple

class Fix(NamedTuple):
    tag: str
    x: float
    y: float

def nearby(xs: list[Fix], radius: float) -> tuple[int,str]:
    if radius < 0:
        raise ValueError("negative radius")
    tags = [f.tag for f in xs if hypot(f.x, f.y) <= radius]
    return len(tags), ",".join(tags)

assert nearby([], 1.0) == (0,"")
assert nearby([Fix("A",3,4), Fix("B",6,0)], 5.0) == (1,"A")
assert nearby([Fix("p",0,0), Fix("q",0,0)], 0.0) == (2,"p,q")
