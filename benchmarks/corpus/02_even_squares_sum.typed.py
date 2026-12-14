def even_sq_sum(n: int) -> int:
    assert n >= 0
    return sum(x * x for x in range(1, n + 1) if x % 2 == 0)

assert even_sq_sum(6) == 56
assert even_sq_sum(0) == 0
assert even_sq_sum(1) == 0
