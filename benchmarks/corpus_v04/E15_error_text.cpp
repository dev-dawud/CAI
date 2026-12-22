#include <cassert>
#include <string>
#include <string_view>

std::string error_text(const std::string& s, const std::string& needle) {
    std::string result;
    std::string_view rest = s;
    bool first = true;
    for (;;) {
        auto end = rest.find("||");
        auto field = rest.substr(0, end);
        if (field.starts_with("ERR:") && field.substr(4).find(needle) != field.npos) {
            if (!first) result += ',';
            result += field.substr(4);
            first = false;
        }
        if (end == rest.npos) break;
        rest.remove_prefix(end + 2);
    }
    return result;
}

int main() {
    using namespace std::string_literals;
    assert(error_text("", "") == "");
    assert(error_text("ERR:a||OK:b||ERR:ab", "a") == "a,ab");
    assert(error_text("ERR:x\0y"s, "\0"s) == "x\0y"s);
    return 0;
}
