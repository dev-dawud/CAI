#include <algorithm>
#include <cassert>
#include <cstdint>
#include <stdexcept>
#include <string>
#include <tuple>
#include <vector>

struct Meter {
    std::string name;
    std::int64_t value;
};

std::tuple<std::string,std::int64_t> report(const std::vector<Meter>& xs) {
    std::string text;
    std::int64_t changed = 0;
    for (const auto& m : xs) {
        auto v = std::clamp<std::int64_t>(m.value, 0, 100);
        if (v < 0 || v > 100) throw std::logic_error("outside interval");
        if (v != m.value) ++changed;
        if (!text.empty()) text += '|';
        text += m.name + "=" + std::to_string(v);
    }
    return {text, changed};
}

int main() {
    assert((report({}) == std::tuple{"",0}));
    assert((report({{"x",-1},{"y",20}}) == std::tuple{"x=0|y=20",1}));
    assert((report({{"p",200}}) == std::tuple{"p=100",1}));
    return 0;
}
