#include <cassert>
#include <cstdint>
#include <vector>

int64_t dot(const std::vector<int64_t>& a, const std::vector<int64_t>& b) {
    assert(a.size() == b.size());
    int64_t total = 0;
    for (size_t i = 0; i < a.size(); ++i) {
        total += a[i] * b[i];
    }
    return total;
}

int main() {
    assert((dot({1, 2, 3}, {4, 5, 6}) == 32));
    assert((dot({}, {}) == 0));
    return 0;
}
