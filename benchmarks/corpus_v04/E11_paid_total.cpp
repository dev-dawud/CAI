#include <cassert>
#include <cstdint>
#include <stdexcept>
#include <vector>

struct Line {
    std::int64_t units, cents;
    bool paid;
};

std::int64_t paid_total(const std::vector<Line>& xs) {
    std::int64_t total = 0;
    for (const auto& line : xs) {
        if (line.units < 0 || line.cents < 0) throw std::invalid_argument("negative line");
        if (line.paid) total += line.units * line.cents;
    }
    if (total < 0) throw std::logic_error("negative total");
    return total;
}

int main() {
    assert(paid_total({}) == 0);
    assert(paid_total({{3,80,true},{1,10,false}}) == 240);
    assert(paid_total({{0,7,true}}) == 0);
    return 0;
}
