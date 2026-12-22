#include <algorithm>
#include <cassert>
#include <cstdint>
#include <tuple>
#include <vector>

std::tuple<std::int64_t,std::int64_t> cashflow(const std::vector<std::int64_t>& deltas) {
    std::int64_t balance = 0, low = 0;
    for (auto delta : deltas) {
        balance += delta;
        low = std::min(low, balance);
    }
    return {balance, low};
}

int main() {
    assert((cashflow({}) == std::tuple{0,0}));
    assert((cashflow({4,-6,7}) == std::tuple{5,-2}));
    assert((cashflow({-1,-2}) == std::tuple{-3,-3}));
    return 0;
}
