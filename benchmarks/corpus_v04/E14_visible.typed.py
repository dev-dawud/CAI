from typing import NamedTuple

class Cell(NamedTuple):
    x: int
    y: int

def visible(p: tuple[Cell,bool], box: tuple[tuple[int,int],tuple[int,int]]) -> bool:
    cell, enabled = p
    (left, right), (top, bottom) = box
    return enabled and left <= cell.x < right and top <= cell.y < bottom

if __name__ == "__main__":
    box = ((1,4),(2,5))
    assert visible((Cell(1,2), True), box)
    assert not visible((Cell(4,2), True), box)
    assert not visible((Cell(1,2), False), box)
