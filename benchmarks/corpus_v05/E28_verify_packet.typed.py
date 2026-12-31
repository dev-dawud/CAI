def verify_packet(header: int, words: list[int]) -> tuple[int, int] | None:
    u = header & 0xFFFFFFFFFFFFFFFF
    ver = (u >> 60) & 0xF
    ch = (u >> 48) & 0xFFF
    decl_len = (u >> 32) & 0xFFFF
    stored_tag = u & 0xFFFFFFFF
    h = 2166136261
    for w in words:
        h = ((h ^ (w & 0xFFFFFFFF)) * 16777619) & 0xFFFFFFFF
    if ver != 11 or decl_len != len(words) or stored_tag != ((~h) & 0xFFFFFFFF):
        return None
    return ch, (ch << 16) | decl_len

assert verify_packet(-5762637196068429254, []) == (7, 458752)
assert verify_packet(-4991114270784460285, [10,20,-1]) == (2748, 180092931)
assert verify_packet(-5762637196068429253, []) is None
