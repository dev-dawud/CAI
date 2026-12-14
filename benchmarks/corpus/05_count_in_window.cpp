#include <cassert>
#include <cstdint>
#include <vector>

int64_t count_win(const std::vector<int64_t>& xs, int64_t lo, int64_t hi, int64_t step) {
    assert(step > 0);
    int64_t cnt = 0;
    for (int64_t x : xs) {
        if (x > lo && x < hi && x % step == 0) ++cnt;
    }
    return cnt;
}

int main() {
    assert((count_win({2, 6, 9, 12, 15, 18}, 3, 18, 3) == 4));
    assert((count_win({}, 0, 10, 2) == 0));
    return 0;
}
