#include <algorithm>
#include <cassert>
#include <cstdint>
#include <optional>
#include <stdexcept>
#include <tuple>
#include <vector>

std::optional<std::tuple<std::int64_t,std::int64_t>> first_breach(
    const std::vector<std::int64_t>& actual,
    const std::vector<std::int64_t>& limit,
    std::int64_t max_over) {
    if (max_over < 0) throw std::invalid_argument("negative max_over");
    const auto n = std::min(actual.size(), limit.size());
    for (std::size_t i = 0; i < n; ++i) {
        const auto diff = actual[i] - limit[i];
        if (diff > max_over) return std::tuple{static_cast<std::int64_t>(i), diff};
    }
    return std::nullopt;
}

int main() {
    assert((first_breach({10,15,25}, {10,10,10}, 5) ==
            std::optional<std::tuple<std::int64_t,std::int64_t>>{{2,15}}));
    assert(first_breach({10,15,999}, {10,15}, 0) == std::nullopt);
    return 0;
}
