from collections import namedtuple

Cell = namedtuple("Cell", "x y")

def visible(p, box):
    cell, enabled = p
    (left, right), (top, bottom) = box
    return enabled and left <= cell.x < right and top <= cell.y < bottom

if __name__ == "__main__":
    box = ((1,4),(2,5))
    assert visible((Cell(1,2), True), box)
    assert not visible((Cell(4,2), True), box)
    assert not visible((Cell(1,2), False), box)
