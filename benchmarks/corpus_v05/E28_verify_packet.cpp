#include <cassert>
#include <cstdint>
#include <optional>
#include <tuple>
#include <vector>

std::optional<std::tuple<std::int64_t,std::int64_t>> verify_packet(
    std::int64_t header, const std::vector<std::int64_t>& words) {
    const auto u = static_cast<std::uint64_t>(header);
    const auto ver = (u >> 60) & 0xFULL;
    const auto ch = (u >> 48) & 0xFFFULL;
    const auto decl_len = (u >> 32) & 0xFFFFULL;
    const auto stored_tag = u & 0xFFFFFFFFULL;
    std::uint64_t h = 2166136261ULL;
    for (auto w : words) {
        const auto w32 = static_cast<std::uint64_t>(w) & 0xFFFFFFFFULL;
        h = ((h ^ w32) * 16777619ULL) & 0xFFFFFFFFULL;
    }
    const auto expected_tag = (~h) & 0xFFFFFFFFULL;
    if (ver != 11ULL || decl_len != words.size() || stored_tag != expected_tag) {
        return std::nullopt;
    }
    return std::tuple{static_cast<std::int64_t>(ch),
                      static_cast<std::int64_t>((ch << 16) | decl_len)};
}

int main() {
    assert((verify_packet(-5762637196068429254LL, {}) ==
            std::optional<std::tuple<std::int64_t,std::int64_t>>{{7,458752}}));
    assert((verify_packet(-4991114270784460285LL, {10,20,-1}) ==
            std::optional<std::tuple<std::int64_t,std::int64_t>>{{2748,180092931}}));
    assert(verify_packet(-5762637196068429253LL, {}) == std::nullopt);
    return 0;
}
