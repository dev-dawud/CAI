def lcg_orbit(seed: int, steps: int, mask: int) -> int:
    if steps < 0 or not 0 <= mask <= 4294967295:
        raise ValueError("invalid orbit bounds")
    s = seed & 0xFFFFFFFF
    hits = 0
    for _ in range(steps):
        s = (s ^ ((s << 13) & 0xFFFFFFFF)) & 0xFFFFFFFF
        s ^= s >> 17
        s = (s ^ ((s << 5) & 0xFFFFFFFF)) & 0xFFFFFFFF
        hits += (s & mask) == mask
    if not 0 <= hits <= steps:
        raise RuntimeError("invalid hit count")
    return hits

assert lcg_orbit(1, 0, 1) == 0
assert lcg_orbit(0, 5, 1) == 0
assert lcg_orbit(1, 200000, 15) == 12529
