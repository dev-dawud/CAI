#include <algorithm>
#include <cassert>
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <stdexcept>
#include <tuple>
#include <vector>

struct Edge {
    std::int64_t from_id, to_id;
};

std::optional<std::tuple<std::int64_t,std::int64_t>> critical_path(
    const std::vector<std::tuple<std::int64_t,std::int64_t>>& durations,
    const std::vector<Edge>& edges) {
    for (const auto& [tid, cost] : durations) {
        (void)tid;
        if (cost <= 0) throw std::invalid_argument("non-positive cost");
    }
    if (durations.empty()) {
        return edges.empty() ? std::optional<std::tuple<std::int64_t,std::int64_t>>{{0,0}} : std::nullopt;
    }
    std::map<std::int64_t,std::int64_t> costs;
    for (const auto& [tid, cost] : durations) {
        if (!costs.emplace(tid, cost).second) return std::nullopt;
    }
    std::map<std::int64_t,std::vector<std::int64_t>> preds;
    for (const auto& e : edges) {
        if (!costs.contains(e.from_id) || !costs.contains(e.to_id)) return std::nullopt;
        preds[e.to_id].push_back(e.from_id);
    }
    std::map<std::int64_t,int> state;
    std::map<std::int64_t,std::int64_t> fin;
    std::function<std::optional<std::int64_t>(std::int64_t)> dfs = [&](std::int64_t v) -> std::optional<std::int64_t> {
        const int st = state[v];
        if (st == 1) return std::nullopt;
        if (st == 2) return fin[v];
        state[v] = 1;
        std::int64_t best_p = 0;
        for (auto u : preds[v]) {
            auto fu = dfs(u);
            if (!fu) return std::nullopt;
            best_p = std::max(best_p, *fu);
        }
        state[v] = 2;
        return fin[v] = costs[v] + best_p;
    };
    std::int64_t best_f = -1, best_id = 0;
    for (const auto& [tid, cost] : costs) {
        (void)cost;
        auto f = dfs(tid);
        if (!f) return std::nullopt;
        if (*f > best_f) { best_f = *f; best_id = tid; }
    }
    return std::tuple{best_f, best_id};
}

int main() {
    assert((critical_path({}, {}) == std::optional<std::tuple<std::int64_t,std::int64_t>>{{0,0}}));
    assert((critical_path({{1,4},{2,6},{3,5}}, {{1,3},{2,3}}) ==
            std::optional<std::tuple<std::int64_t,std::int64_t>>{{11,3}}));
    assert(critical_path({{1,4},{2,4}}, {{1,2},{2,1}}) == std::nullopt);
    return 0;
}
