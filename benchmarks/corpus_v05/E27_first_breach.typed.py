def first_breach(
    actual: list[int], limit: list[int], max_over: int
) -> tuple[int, int] | None:
    if max_over < 0:
        raise ValueError("negative max_over")
    for i, (a, lim) in enumerate(zip(actual, limit)):
        diff = a - lim
        if diff > max_over:
            return i, diff
    return None

assert first_breach([10,15,25], [10,10,10], 5) == (2, 15)
assert first_breach([10,15,999], [10,15], 0) is None
