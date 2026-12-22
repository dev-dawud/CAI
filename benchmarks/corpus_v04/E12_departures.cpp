#include <cassert>
#include <cstdint>
#include <string>
#include <vector>

struct Host {
    std::string name;
    std::int64_t port;
    bool operator==(const Host&) const = default;
};

struct Route {
    Host target;
    bool tls;
    bool operator==(const Route&) const = default;
};

std::int64_t departures(const std::vector<Route>& xs, const Route& home) {
    std::int64_t n = 0;
    for (std::size_t i = 1; i < xs.size(); ++i)
        if (xs[i-1] == home && xs[i] != home) ++n;
    return n;
}

int main() {
    Route home{{"a",80},false};
    assert(departures({}, home) == 0);
    assert(departures({home,{{"b",80},false}}, home) == 1);
    assert(departures({home}, home) == 0);
    return 0;
}
