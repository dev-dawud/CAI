#include <algorithm>
#include <cassert>
#include <cstdint>
#include <vector>

int64_t count_at_cap(const std::vector<int64_t>& xs, int64_t lo, int64_t hi) {
    assert(lo <= hi);
    int64_t cnt = 0;
    for (int64_t x : xs) {
        if (std::clamp(x, lo, hi) == hi) ++cnt;
    }
    return cnt;
}

int main() {
    assert((count_at_cap({1, 12, 10, -3, 25}, 0, 10) == 3));
    assert((count_at_cap({}, 0, 10) == 0));
    return 0;
}
