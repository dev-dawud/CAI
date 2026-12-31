#include <cassert>
#include <cctype>
#include <charconv>
#include <cmath>
#include <cstdint>
#include <string>
#include <system_error>
#include <tuple>

std::tuple<bool,std::string> parse_endpoint(const std::string& spec) {
    const auto at = spec.find('@');
    if (at == std::string::npos || spec.find('@', at + 1) != std::string::npos) {
        return {false, "ERR_FMT"};
    }
    const auto left = spec.substr(0, at);
    const auto tout_s = spec.substr(at + 1);
    const auto col = left.find(':');
    if (col == std::string::npos || left.find(':', col + 1) != std::string::npos) {
        return {false, "ERR_FMT"};
    }
    const auto host = left.substr(0, col);
    const auto port_s = left.substr(col + 1);
    if (host.empty() || host.front() == '.' || host.front() == '-' ||
        host.back() == '.' || host.back() == '-') {
        return {false, "ERR_HOST"};
    }
    for (unsigned char c : host) {
        if (!(std::isalnum(c) || c == '.' || c == '-')) return {false, "ERR_HOST"};
    }
    std::int64_t port = 0;
    auto [p_end, p_ec] = std::from_chars(port_s.data(), port_s.data() + port_s.size(), port, 10);
    if (port_s.empty() || p_ec != std::errc{} || p_end != port_s.data() + port_s.size() ||
        port < 1 || port > 65535) {
        return {false, "ERR_PORT"};
    }
    double tout = 0.0;
    auto [t_end, t_ec] = std::from_chars(tout_s.data(), tout_s.data() + tout_s.size(), tout);
    if (tout_s.empty() || t_ec != std::errc{} || t_end != tout_s.data() + tout_s.size() ||
        !std::isfinite(tout) || !(tout > 0.0 && tout <= 60.0)) {
        return {false, "ERR_TIMEOUT"};
    }
    return {true, host + ":" + std::to_string(port) + "@" + tout_s};
}

int main() {
    assert((parse_endpoint("api.local:08080@0.25") == std::tuple{true, std::string("api.local:8080@0.25")}));
    assert((parse_endpoint(":99999@bad") == std::tuple{false, std::string("ERR_HOST")}));
    assert((parse_endpoint("api.local:80@0.0") == std::tuple{false, std::string("ERR_TIMEOUT")}));
    return 0;
}
