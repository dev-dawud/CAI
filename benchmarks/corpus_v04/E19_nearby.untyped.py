from collections import namedtuple
from math import hypot

Fix = namedtuple("Fix", "tag x y")

def nearby(xs, radius):
    if radius < 0:
        raise ValueError("negative radius")
    tags = [f.tag for f in xs if hypot(f.x, f.y) <= radius]
    return len(tags), ",".join(tags)

assert nearby([], 1.0) == (0,"")
assert nearby([Fix("A",3,4), Fix("B",6,0)], 5.0) == (1,"A")
assert nearby([Fix("p",0,0), Fix("q",0,0)], 0.0) == (2,"p,q")
