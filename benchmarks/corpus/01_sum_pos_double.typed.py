def spd(xs: list[int]) -> int:
    assert len(xs) > 0
    return sum(x * 2 for x in xs if x > 0)

assert spd([1, -2, 3]) == 8
assert spd([-5, -1]) == 0
assert spd([10]) == 20
