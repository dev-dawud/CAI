#include <cassert>
#include <cstdint>
#include <stdexcept>

std::int64_t lcg_orbit(std::int64_t seed, std::int64_t steps, std::int64_t mask) {
    if (steps < 0 || mask < 0 || mask > 4294967295LL) {
        throw std::invalid_argument("invalid orbit bounds");
    }
    constexpr std::uint64_t m32 = 0xFFFFFFFFULL;
    std::uint64_t s = static_cast<std::uint64_t>(seed) & m32;
    const std::uint64_t u_mask = static_cast<std::uint64_t>(mask);
    std::int64_t hits = 0;
    for (std::int64_t i = 0; i < steps; ++i) {
        s = (s ^ ((s << 13) & m32)) & m32;
        s ^= (s >> 17);
        s = (s ^ ((s << 5) & m32)) & m32;
        if ((s & u_mask) == u_mask) ++hits;
    }
    if (hits < 0 || hits > steps) throw std::logic_error("invalid hit count");
    return hits;
}

int main() {
    assert(lcg_orbit(1, 0, 1) == 0);
    assert(lcg_orbit(0, 5, 1) == 0);
    assert(lcg_orbit(1, 200000, 15) == 12529);
    return 0;
}
