#include <algorithm>
#include <cassert>
#include <cstdint>
#include <stdexcept>
#include <vector>

std::vector<std::int64_t> clip(const std::vector<std::int64_t>& xs, std::int64_t lo, std::int64_t hi) {
    if (lo > hi) throw std::invalid_argument("reversed interval");
    auto result = xs;
    for (auto& x : result) {
        x = std::clamp(x, lo, hi);
        if (x < lo || x > hi) throw std::logic_error("outside interval");
    }
    return result;
}

int main() {
    assert((clip({-1,3,7},0,5) == std::vector<std::int64_t>{0,3,5}));
    assert(clip({},1,2).empty());
    assert((clip({1,2},0,0) == std::vector<std::int64_t>{0,0}));
    return 0;
}
