#include <cassert>
#include <cstdint>
#include <vector>

int64_t spd(const std::vector<int64_t>& xs) {
    assert(!xs.empty());
    int64_t total = 0;
    for (int64_t x : xs) {
        if (x > 0) total += x * 2;
    }
    return total;
}

int main() {
    assert((spd({1, -2, 3}) == 8));
    assert((spd({-5, -1}) == 0));
    assert((spd({10}) == 20));
    return 0;
}
