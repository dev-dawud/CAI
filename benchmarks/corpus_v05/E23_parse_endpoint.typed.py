import math

def parse_endpoint(spec: str) -> tuple[bool, str]:
    at = spec.split("@")
    if len(at) != 2:
        return False, "ERR_FMT"
    hp = at[0].split(":")
    if len(hp) != 2:
        return False, "ERR_FMT"
    host, port_s = hp
    tout_s = at[1]
    if (not host or host[0] in ".-" or host[-1] in ".-"
            or not all(c.isascii() and (c.isalnum() or c in ".-") for c in host)):
        return False, "ERR_HOST"
    if not port_s or not port_s.isascii() or not port_s.isdigit():
        return False, "ERR_PORT"
    port = int(port_s)
    if not 1 <= port <= 65535:
        return False, "ERR_PORT"
    if not tout_s or tout_s != tout_s.strip() or tout_s[0] == "+" or "_" in tout_s:
        return False, "ERR_TIMEOUT"
    try:
        tout = float(tout_s)
    except ValueError:
        return False, "ERR_TIMEOUT"
    if not math.isfinite(tout) or not 0.0 < tout <= 60.0:
        return False, "ERR_TIMEOUT"
    return True, f"{host}:{port}@{tout_s}"

assert parse_endpoint("api.local:08080@0.25") == (True, "api.local:8080@0.25")
assert parse_endpoint(":99999@bad") == (False, "ERR_HOST")
assert parse_endpoint("api.local:80@0.0") == (False, "ERR_TIMEOUT")
