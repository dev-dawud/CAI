def collatz(n: int) -> int:
    assert n >= 1
    if n == 1:
        return 0
    nxt = n // 2 if n % 2 == 0 else 3 * n + 1
    return 1 + collatz(nxt)

assert collatz(1) == 0
assert collatz(6) == 8
assert collatz(27) == 111
