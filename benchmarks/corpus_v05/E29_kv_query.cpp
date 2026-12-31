#include <algorithm>
#include <cassert>
#include <charconv>
#include <cstdint>
#include <map>
#include <optional>
#include <stdexcept>
#include <string>
#include <system_error>
#include <tuple>
#include <vector>

std::optional<std::tuple<std::int64_t,std::int64_t,std::int64_t>> kv_query(
    const std::vector<std::string>& lines, const std::string& metric) {
    if (metric.empty()) throw std::invalid_argument("empty metric");
    std::vector<std::int64_t> vals;
    for (const auto& line : lines) {
        std::map<std::string,std::string> kvs;
        bool malformed = false, any_tok = false;
        std::size_t pos = 0;
        while (pos < line.size()) {
            while (pos < line.size() && line[pos] == ' ') ++pos;
            if (pos >= line.size()) break;
            const auto end = line.find(' ', pos);
            const auto tok = line.substr(pos, end == std::string::npos ? std::string::npos : end - pos);
            pos = (end == std::string::npos) ? line.size() : end + 1;
            any_tok = true;
            const auto eq = tok.find('=');
            if (eq == std::string::npos || eq == 0) { malformed = true; break; }
            kvs[tok.substr(0, eq)] = tok.substr(eq + 1);
        }
        if (!any_tok || malformed || kvs["status"] != "ok") continue;
        auto it = kvs.find(metric);
        if (it == kvs.end() || it->second.empty()) continue;
        std::int64_t v = 0;
        const auto& s = it->second;
        auto [ptr, ec] = std::from_chars(s.data(), s.data() + s.size(), v, 10);
        if (ec == std::errc{} && ptr == s.data() + s.size()) vals.push_back(v);
    }
    if (vals.empty()) return std::nullopt;
    std::sort(vals.begin(), vals.end());
    const auto n = static_cast<std::int64_t>(vals.size());
    const auto mn = vals[0];
    const auto med = vals[static_cast<std::size_t>((n - 1) / 2)];
    if (n < 1 || mn > med) throw std::logic_error("invalid summary");
    return std::tuple{n, mn, med};
}

int main() {
    assert((kv_query({"status=ok ms=30","ms=bad status=ok ms=10","bad status=ok ms=5"}, "ms") ==
            std::optional<std::tuple<std::int64_t,std::int64_t,std::int64_t>>{{2,10,10}}));
    assert(kv_query({"status=err ms=10"}, "ms") == std::nullopt);
    return 0;
}
