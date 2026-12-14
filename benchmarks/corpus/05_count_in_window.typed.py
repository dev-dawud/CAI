def count_win(xs: list[int], lo: int, hi: int, step: int) -> int:
    assert step > 0
    return sum(1 for x in xs if lo < x < hi and x % step == 0)

assert count_win([2, 6, 9, 12, 15, 18], 3, 18, 3) == 4
assert count_win([], 0, 10, 2) == 0
