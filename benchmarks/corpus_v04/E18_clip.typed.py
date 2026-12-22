def clip(xs: list[int], lo: int, hi: int) -> list[int]:
    if lo > hi:
        raise ValueError("reversed interval")
    result = [min(hi, max(lo, x)) for x in xs]
    if any(x < lo or x > hi for x in result):
        raise RuntimeError("outside interval")
    return result

assert clip([-1,3,7], 0, 5) == [0,3,5]
assert clip([], 1, 2) == []
assert clip([1,2], 0, 0) == [0,0]
