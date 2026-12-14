#include <algorithm>
#include <cassert>
#include <cstdint>
#include <vector>

bool valid_batch(const std::vector<int64_t>& xs, int64_t thr) {
    return !xs.empty() &&
           std::all_of(xs.begin(), xs.end(), [](int64_t x) { return x > 0; }) &&
           std::any_of(xs.begin(), xs.end(), [thr](int64_t x) { return x >= thr; });
}

int main() {
    assert((valid_batch({2, 5, 12}, 10)));
    assert((!valid_batch({2, -1, 12}, 10)));
    assert((!valid_batch({2, 5, 9}, 10)));
    assert((!valid_batch({}, 10)));
    return 0;
}
