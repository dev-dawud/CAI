#include <cassert>
#include <cstdint>

int64_t collatz(int64_t n) {
    assert(n >= 1);
    if (n == 1) return 0;
    int64_t next = (n % 2 == 0) ? (n / 2) : (3 * n + 1);
    return 1 + collatz(next);
}

int main() {
    assert(collatz(1) == 0);
    assert(collatz(6) == 8);
    assert(collatz(27) == 111);
    return 0;
}
