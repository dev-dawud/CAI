from itertools import pairwise
from typing import NamedTuple

class Host(NamedTuple):
    name: str
    port: int

class Route(NamedTuple):
    target: Host
    tls: bool

def departures(xs: list[Route], home: Route) -> int:
    return sum(a == home and b != home for a, b in pairwise(xs))

if __name__ == "__main__":
    home = Route(Host("a",80), False)
    assert departures([], home) == 0
    assert departures([home, Route(Host("b",80), False)], home) == 1
    assert departures([home], home) == 0
