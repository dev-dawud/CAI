def abs_i(x: int) -> int:
    return -x if x < 0 else x

def max_delta(xs: list[int], target: int) -> int:
    assert len(xs) > 0
    return max(abs_i(x - target) for x in xs)

assert max_delta([10, 3, 19, 8], 10) == 9
assert max_delta([5], 5) == 0
