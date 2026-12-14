#include <cassert>
#include <cstdint>
#include <vector>

int64_t abs_i(int64_t x) {
    return x < 0 ? -x : x;
}

int64_t max_delta(const std::vector<int64_t>& xs, int64_t target) {
    assert(!xs.empty());
    int64_t best = abs_i(xs[0] - target);
    for (int64_t x : xs) {
        int64_t d = abs_i(x - target);
        if (d > best) best = d;
    }
    return best;
}

int main() {
    assert((max_delta({10, 3, 19, 8}, 10) == 9));
    assert((max_delta({5}, 5) == 0));
    return 0;
}
