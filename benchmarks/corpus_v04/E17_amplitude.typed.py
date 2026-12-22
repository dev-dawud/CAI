from math import sqrt

def amplitude(power: float) -> float:
    if power < 0:
        raise ValueError("negative power")
    result = sqrt(power)
    if not 0 <= result <= 1:
        raise RuntimeError("amplitude out of range")
    return result

assert amplitude(0.0) == 0.0
assert amplitude(0.0625) == 0.25
assert amplitude(1.0) == 1.0
