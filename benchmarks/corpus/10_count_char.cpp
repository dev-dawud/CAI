#include <cassert>
#include <cstdint>
#include <string>

int64_t count_char(const std::string& s, const std::string& ch) {
    assert(ch.size() == 1);
    int64_t cnt = 0;
    for (char c : s) {
        if (c == ch[0]) ++cnt;
    }
    return cnt;
}

int main() {
    assert(count_char("banana", "a") == 3);
    assert(count_char("banana", "z") == 0);
    assert(count_char("", "a") == 0);
    return 0;
}
