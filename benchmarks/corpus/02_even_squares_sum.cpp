#include <cassert>
#include <cstdint>

int64_t even_sq_sum(int64_t n) {
    assert(n >= 0);
    int64_t total = 0;
    for (int64_t x = 1; x <= n; ++x) {
        if (x % 2 == 0) total += x * x;
    }
    return total;
}

int main() {
    assert(even_sq_sum(6) == 56);
    assert(even_sq_sum(0) == 0);
    assert(even_sq_sum(1) == 0);
    return 0;
}
