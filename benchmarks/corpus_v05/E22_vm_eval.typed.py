def vm_eval(instrs: list[str]) -> int | None:
    acc, reg = 0, 0
    for s in instrs:
        if s == "neg":
            acc = -acc
        elif s == "swap":
            acc, reg = reg, acc
        elif s == "add_reg":
            acc += reg
        elif s == "halt":
            return acc
        else:
            ps = s.split(" ")
            if len(ps) != 2 or not ps[1]:
                return None
            op, ns = ps
            d = ns[1:] if ns[0] == "-" else ns
            if not d or not d.isascii() or not d.isdigit():
                return None
            n = int(ns)
            if not -(2**63) <= n < 2**63:
                return None
            if op == "set":
                acc = n
            elif op == "add":
                acc += n
            elif op == "sub":
                acc -= n
            elif op == "mul":
                acc *= n
            elif op == "div" and n != 0:
                q = abs(acc) // abs(n)
                acc = -q if (acc < 0) ^ (n < 0) else q
            else:
                return None
    return acc

assert vm_eval(["set 10","swap","set 25","add_reg","div -4"]) == -8
assert vm_eval(["set 9","halt","bad"]) == 9
assert vm_eval(["set 5","div 0"]) is None
