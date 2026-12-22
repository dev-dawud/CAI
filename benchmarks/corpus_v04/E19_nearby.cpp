#include <cassert>
#include <cmath>
#include <cstdint>
#include <stdexcept>
#include <string>
#include <tuple>
#include <vector>

struct Fix {
    std::string tag;
    double x, y;
};

std::tuple<std::int64_t,std::string> nearby(const std::vector<Fix>& xs, double radius) {
    if (radius < 0) throw std::invalid_argument("negative radius");
    std::int64_t n = 0;
    std::string tags;
    for (const auto& f : xs) {
        if (std::hypot(f.x, f.y) <= radius) {
            if (n++) tags += ',';
            tags += f.tag;
        }
    }
    return {n, tags};
}

int main() {
    assert((nearby({},1.0) == std::tuple{0,""}));
    assert((nearby({{"A",3,4},{"B",6,0}},5.0) == std::tuple{1,"A"}));
    assert((nearby({{"p",0,0},{"q",0,0}},0.0) == std::tuple{2,"p,q"}));
    return 0;
}
