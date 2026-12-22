def cashflow(deltas: list[int]) -> tuple[int,int]:
    balance = low = 0
    for delta in deltas:
        balance += delta
        low = min(low, balance)
    return balance, low

assert cashflow([]) == (0,0)
assert cashflow([4,-6,7]) == (5,-2)
assert cashflow([-1,-2]) == (-3,-3)
