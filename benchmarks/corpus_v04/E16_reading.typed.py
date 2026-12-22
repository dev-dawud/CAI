def reading(id: int, v: float, ok: bool) -> str:
    return f"{id}/{v or 0:g}/{str(ok).lower()}"

assert reading(4, 1.0, True) == "4/1/true"
assert reading(-1, 0.25, False) == "-1/0.25/false"
assert reading(0, -0.0, True) == "0/0/true"
