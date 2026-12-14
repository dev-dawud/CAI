def dot(a: list[int], b: list[int]) -> int:
    assert len(a) == len(b)
    return sum(a[i] * b[i] for i in range(len(a)))

assert dot([1, 2, 3], [4, 5, 6]) == 32
assert dot([], []) == 0
