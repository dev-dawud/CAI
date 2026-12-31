#include <algorithm>
#include <cassert>
#include <cstdint>
#include <stdexcept>
#include <string>
#include <vector>

struct Trial {
    std::string name;
    std::int64_t tier;
    double score;
};

std::vector<std::string> leaderboard(const std::vector<Trial>& xs, std::int64_t top_k) {
    if (top_k < 0) throw std::invalid_argument("negative top_k");
    auto ranked = xs;
    std::stable_sort(ranked.begin(), ranked.end(), [](const Trial& a, const Trial& b) {
        if (a.tier != b.tier) return a.tier < b.tier;
        return a.score > b.score;
    });
    const auto n = std::min<std::size_t>(static_cast<std::size_t>(top_k), ranked.size());
    std::vector<std::string> out;
    out.reserve(n);
    for (std::size_t i = 0; i < n; ++i) out.push_back(ranked[i].name);
    return out;
}

int main() {
    assert(leaderboard({}, 2).empty());
    assert((leaderboard({{"b",1,-0.0},{"a",1,0.0},{"top",0,1.5}}, 3) ==
            std::vector<std::string>{"top","b","a"}));
    return 0;
}
