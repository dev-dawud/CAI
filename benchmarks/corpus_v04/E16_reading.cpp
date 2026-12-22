#include <cassert>
#include <charconv>
#include <cstdint>
#include <string>

std::string reading(std::int64_t id, double v, bool ok) {
    char buf[64];
    auto end = std::to_chars(buf, buf + sizeof(buf), v == 0 ? 0.0 : v).ptr;
    return std::to_string(id) + "/" + std::string(buf, end) + (ok ? "/true" : "/false");
}

int main() {
    assert(reading(4, 1.0, true) == "4/1/true");
    assert(reading(-1, 0.25, false) == "-1/0.25/false");
    assert(reading(0, -0.0, true) == "0/0/true");
    return 0;
}
