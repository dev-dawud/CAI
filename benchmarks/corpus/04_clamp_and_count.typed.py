def count_at_cap(xs: list[int], lo: int, hi: int) -> int:
    assert lo <= hi
    return sum(1 for x in xs if (lo if x < lo else hi if x > hi else x) == hi)

assert count_at_cap([1, 12, 10, -3, 25], 0, 10) == 3
assert count_at_cap([], 0, 10) == 0
