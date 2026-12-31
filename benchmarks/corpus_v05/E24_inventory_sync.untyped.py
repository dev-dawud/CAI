def inventory_sync(initial, deltas):
    if any(not s or q <= 0 for s, q in initial) or any(not s for s, _ in deltas):
        raise ValueError("invalid sku or quantity")
    stock = {}
    for sku, qty in initial:
        stock[sku] = stock.get(sku, 0) + qty
    for sku, d in deltas:
        nxt = stock.get(sku, 0) + d
        if nxt <= 0:
            stock.pop(sku, None)
        else:
            stock[sku] = nxt
    return stock

assert inventory_sync([], []) == {}
assert inventory_sync([("a",5),("b",3)], [("a",-5),("b",-1),("c",4)]) == {"b":2,"c":4}
