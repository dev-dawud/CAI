#include <cassert>
#include <charconv>
#include <cstdint>
#include <optional>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

std::optional<std::int64_t> vm_eval(const std::vector<std::string>& instrs) {
    std::int64_t acc = 0, reg = 0;
    for (const auto& s : instrs) {
        if (s == "neg") { acc = -acc; continue; }
        if (s == "swap") { std::swap(acc, reg); continue; }
        if (s == "add_reg") { acc += reg; continue; }
        if (s == "halt") return acc;
        const auto sp = s.find(' ');
        if (sp == std::string::npos || s.find(' ', sp + 1) != std::string::npos) return std::nullopt;
        const auto op = s.substr(0, sp);
        const char* first = s.data() + sp + 1;
        const char* last = s.data() + s.size();
        if (first == last) return std::nullopt;
        std::int64_t n = 0;
        auto [ptr, ec] = std::from_chars(first, last, n, 10);
        if (ec != std::errc{} || ptr != last) return std::nullopt;
        if (op == "set") acc = n;
        else if (op == "add") acc += n;
        else if (op == "sub") acc -= n;
        else if (op == "mul") acc *= n;
        else if (op == "div") {
            if (n == 0) return std::nullopt;
            acc /= n;
        } else return std::nullopt;
    }
    return acc;
}

int main() {
    assert(vm_eval({"set 10","swap","set 25","add_reg","div -4"}) == std::optional<std::int64_t>{-8});
    assert(vm_eval({"set 9","halt","bad"}) == std::optional<std::int64_t>{9});
    assert(vm_eval({"set 5","div 0"}) == std::nullopt);
    return 0;
}
