def error_text(s: bytes, needle: bytes) -> bytes:
    return b",".join(f[4:] for f in s.split(b"||") if f.startswith(b"ERR:") and needle in f[4:])

assert error_text(b"", b"") == b""
assert error_text(b"ERR:a||OK:b||ERR:ab", b"a") == b"a,ab"
assert error_text(b"ERR:x\0y", b"\0") == b"x\0y"
