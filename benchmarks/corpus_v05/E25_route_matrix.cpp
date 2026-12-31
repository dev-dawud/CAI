#include <cassert>
#include <cstdint>
#include <map>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

struct Hop {
    std::string src, dst;
    std::int64_t bytes;
};

std::vector<std::string> route_matrix(const std::vector<Hop>& hops, std::int64_t min_bytes) {
    if (min_bytes < 0) throw std::invalid_argument("negative min_bytes");
    for (const auto& h : hops) {
        if (h.bytes < 0) throw std::invalid_argument("negative hop bytes");
    }
    std::map<std::pair<std::string,std::string>,std::int64_t> totals;
    for (const auto& h : hops) {
        if (h.src != h.dst) totals[{h.src, h.dst}] += h.bytes;
    }
    std::vector<std::string> out;
    for (const auto& [edge, total] : totals) {
        if (total >= min_bytes) out.push_back(edge.first + "->" + edge.second + ":" + std::to_string(total));
    }
    return out;
}

int main() {
    assert(route_matrix({}, 0).empty());
    assert((route_matrix({{"b","a",10},{"a","b",5},{"a","a",50},{"b","a",8}}, 10) ==
            std::vector<std::string>{"b->a:18"}));
    return 0;
}
