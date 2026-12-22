#include <cassert>
#include <cstdint>
#include <tuple>

struct Cell { std::int64_t x, y; };
using Interval = std::tuple<std::int64_t,std::int64_t>;

bool visible(const std::tuple<Cell,bool>& p, const std::tuple<Interval,Interval>& box) {
    const auto& [cell, enabled] = p;
    const auto& [left, right] = std::get<0>(box);
    const auto& [top, bottom] = std::get<1>(box);
    return enabled && left <= cell.x && cell.x < right && top <= cell.y && cell.y < bottom;
}

int main() {
    std::tuple<Interval,Interval> box{{1,4},{2,5}};
    assert(visible({{1,2},true}, box));
    assert(!visible({{4,2},true}, box));
    assert(!visible({{1,2},false}, box));
    return 0;
}
