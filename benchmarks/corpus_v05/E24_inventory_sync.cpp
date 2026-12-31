#include <cassert>
#include <cstdint>
#include <map>
#include <stdexcept>
#include <string>
#include <tuple>
#include <vector>

std::map<std::string,std::int64_t> inventory_sync(
    const std::vector<std::tuple<std::string,std::int64_t>>& initial,
    const std::vector<std::tuple<std::string,std::int64_t>>& deltas) {
    for (const auto& [sku, qty] : initial) {
        if (sku.empty() || qty <= 0) throw std::invalid_argument("invalid initial item");
    }
    for (const auto& [sku, d] : deltas) {
        (void)d;
        if (sku.empty()) throw std::invalid_argument("empty delta sku");
    }
    std::map<std::string,std::int64_t> stock;
    for (const auto& [sku, qty] : initial) stock[sku] += qty;
    for (const auto& [sku, d] : deltas) {
        const auto nxt = stock[sku] + d;
        if (nxt <= 0) stock.erase(sku);
        else stock[sku] = nxt;
    }
    return stock;
}

int main() {
    assert((inventory_sync({}, {}) == std::map<std::string,std::int64_t>{}));
    assert((inventory_sync({{"a",5},{"b",3}}, {{"a",-5},{"b",-1},{"c",4}}) ==
            std::map<std::string,std::int64_t>{{"b",2},{"c",4}}));
    return 0;
}
