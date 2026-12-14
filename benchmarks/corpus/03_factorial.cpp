#include <cassert>
#include <cstdint>

int64_t fact(int64_t n) {
    assert(n >= 0);
    return n <= 1 ? 1 : n * fact(n - 1);
}

int main() {
    assert(fact(0) == 1);
    assert(fact(1) == 1);
    assert(fact(6) == 720);
    assert(fact(10) == 3628800);
    return 0;
}
