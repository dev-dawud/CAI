def valid_batch(xs: list[int], thr: int) -> bool:
    return len(xs) > 0 and all(x > 0 for x in xs) and any(x >= thr for x in xs)

assert valid_batch([2, 5, 12], 10)
assert not valid_batch([2, -1, 12], 10)
assert not valid_batch([2, 5, 9], 10)
assert not valid_batch([], 10)
