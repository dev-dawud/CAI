def count_char(s: str, ch: str) -> int:
    assert len(ch) == 1
    return sum(1 for c in s if c == ch)

assert count_char("banana", "a") == 3
assert count_char("banana", "z") == 0
assert count_char("", "a") == 0
