def fact(n: int) -> int:
    assert n >= 0
    return 1 if n <= 1 else n * fact(n - 1)

assert fact(0) == 1
assert fact(1) == 1
assert fact(6) == 720
assert fact(10) == 3628800
