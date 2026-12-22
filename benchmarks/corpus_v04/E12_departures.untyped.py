from collections import namedtuple
from itertools import pairwise

Host = namedtuple("Host", "name port")
Route = namedtuple("Route", "target tls")

def departures(xs, home):
    return sum(a == home and b != home for a, b in pairwise(xs))

if __name__ == "__main__":
    home = Route(Host("a",80), False)
    assert departures([], home) == 0
    assert departures([home, Route(Host("b",80), False)], home) == 1
    assert departures([home], home) == 0
