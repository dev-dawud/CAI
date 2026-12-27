#include "diag.h"

#include <cstdio>
#include <sstream>
#include <utility>

namespace cai {

namespace {

std::size_t valid_utf8_seq_len(std::string_view text, std::size_t pos) noexcept {
    if (pos >= text.size()) {
        return 0;
    }
    const auto b0 = static_cast<unsigned char>(text[pos]);
    if (b0 < 0x80) {
        return 1;
    }
    auto is_cont = [&](std::size_t idx) noexcept -> bool {
        return idx < text.size() && (static_cast<unsigned char>(text[idx]) & 0xC0u) == 0x80u;
    };
    if (b0 >= 0xC2 && b0 <= 0xDF) {
        return is_cont(pos + 1) ? 2 : 0;
    }
    if (b0 == 0xE0) {
        if (pos + 2 < text.size()) {
            const auto b1 = static_cast<unsigned char>(text[pos + 1]);
            if (b1 >= 0xA0 && b1 <= 0xBF && is_cont(pos + 2)) {
                return 3;
            }
        }
        return 0;
    }
    if ((b0 >= 0xE1 && b0 <= 0xEC) || (b0 >= 0xEE && b0 <= 0xEF)) {
        return (is_cont(pos + 1) && is_cont(pos + 2)) ? 3 : 0;
    }
    if (b0 == 0xED) {
        if (pos + 2 < text.size()) {
            const auto b1 = static_cast<unsigned char>(text[pos + 1]);
            if (b1 >= 0x80 && b1 <= 0x9F && is_cont(pos + 2)) {
                return 3;
            }
        }
        return 0;
    }
    if (b0 == 0xF0) {
        if (pos + 3 < text.size()) {
            const auto b1 = static_cast<unsigned char>(text[pos + 1]);
            if (b1 >= 0x90 && b1 <= 0xBF && is_cont(pos + 2) && is_cont(pos + 3)) {
                return 4;
            }
        }
        return 0;
    }
    if (b0 >= 0xF1 && b0 <= 0xF3) {
        return (is_cont(pos + 1) && is_cont(pos + 2) && is_cont(pos + 3)) ? 4 : 0;
    }
    if (b0 == 0xF4) {
        if (pos + 3 < text.size()) {
            const auto b1 = static_cast<unsigned char>(text[pos + 1]);
            if (b1 >= 0x80 && b1 <= 0x8F && is_cont(pos + 2) && is_cont(pos + 3)) {
                return 4;
            }
        }
        return 0;
    }
    return 0;
}

std::string truncate_for_ai_json(std::string_view text, std::size_t max_bytes = 64) {
    if (text.size() <= max_bytes) {
        return std::string(text);
    }
    std::size_t cut = 0;
    while (cut < text.size()) {
        const std::size_t step = valid_utf8_seq_len(text, cut);
        const std::size_t adv = step > 0 ? step : 1;
        if (cut + adv > max_bytes) {
            break;
        }
        cut += adv;
    }
    std::string out(text.substr(0, cut));
    out += "...";
    return out;
}

} // namespace

void DiagBag::report(std::string code,
                     int line,
                     int col,
                     std::string got,
                     std::string want,
                     std::string hint) {
    report_in_file(default_file_, std::move(code), line, col,
                   std::move(got), std::move(want), std::move(hint));
}

void DiagBag::report_in_file(std::string file,
                             std::string code,
                             int line,
                             int col,
                             std::string got,
                             std::string want,
                             std::string hint) {
    errors_.push_back(Diagnostic{
        std::move(code),
        std::move(file),
        line,
        col,
        std::move(got),
        std::move(want),
        std::move(hint),
    });
}

std::string DiagBag::json_escape(std::string_view text) {
    std::string out;
    out.reserve(text.size() + 4);
    for (std::size_t i = 0; i < text.size();) {
        const auto ch = static_cast<unsigned char>(text[i]);
        if (ch < 0x80) {
            switch (ch) {
                case '"':  out += "\\\""; break;
                case '\\': out += "\\\\"; break;
                case '\b': out += "\\b";  break;
                case '\f': out += "\\f";  break;
                case '\n': out += "\\n";  break;
                case '\r': out += "\\r";  break;
                case '\t': out += "\\t";  break;
                default:
                    if (ch < 0x20) {
                        char buf[8];
                        std::snprintf(buf, sizeof(buf), "\\u%04x", static_cast<unsigned int>(ch));
                        out += buf;
                    } else {
                        out.push_back(static_cast<char>(ch));
                    }
                    break;
            }
            ++i;
            continue;
        }
        const std::size_t seq_len = valid_utf8_seq_len(text, i);
        if (seq_len > 0) {
            out.append(text.substr(i, seq_len));
            i += seq_len;
        } else {
            char buf[8];
            std::snprintf(buf, sizeof(buf), "\\u%04x", static_cast<unsigned int>(ch));
            out += buf;
            ++i;
        }
    }
    return out;
}

std::string DiagBag::format_human(std::string_view filename) const {
    if (errors_.empty()) {
        return std::string(filename) + ": ok\n";
    }
    std::ostringstream oss;
    for (const auto& err : errors_) {
        const std::string_view loc_file = err.file.empty() ? filename : std::string_view(err.file);
        oss << loc_file << ":" << err.line << ":" << err.col
            << ": error[" << err.code << "]";
        if (!err.got.empty() || !err.want.empty()) {
            oss << ":";
            if (!err.got.empty()) {
                oss << " got '" << err.got << "'";
            }
            if (!err.want.empty()) {
                if (!err.got.empty()) {
                    oss << ",";
                }
                oss << " want '" << err.want << "'";
            }
        }
        if (!err.hint.empty()) {
            oss << " (hint: " << err.hint << ")";
        }
        oss << "\n";
    }
    return oss.str();
}

std::string DiagBag::format_ai_json(double elapsed_ms) const {
    char ms_buf[32];
    std::snprintf(ms_buf, sizeof(ms_buf), "%.3f", elapsed_ms < 0.0 ? 0.0 : elapsed_ms);

    std::string out;
    if (errors_.empty()) {
        out.reserve(48);
        out += "{\"ok\":true,\"ms\":";
        out += ms_buf;
        out += "}";
        return out;
    }

    constexpr std::size_t kMaxAiJsonErrors = 5;
    const std::size_t emit_count =
        errors_.size() < kMaxAiJsonErrors ? errors_.size() : kMaxAiJsonErrors;
    const std::size_t omitted_count = errors_.size() - emit_count;

    out.reserve(128 + emit_count * 128);
    out += "{\"ok\":false,\"ms\":";
    out += ms_buf;
    out += ",\"err\":[";
    for (std::size_t i = 0; i < emit_count; ++i) {
        if (i > 0) {
            out.push_back(',');
        }
        const auto& e = errors_[i];
        out += "{\"code\":\"";
        out += json_escape(e.code);
        if (!e.file.empty()) {
            out += "\",\"file\":\"";
            out += json_escape(e.file);
        }
        out += "\",\"line\":";
        out += std::to_string(e.line);
        out += ",\"col\":";
        out += std::to_string(e.col);
        if (!e.got.empty()) {
            out += ",\"got\":\"";
            out += json_escape(truncate_for_ai_json(e.got));
            out += "\"";
        }
        if (!e.want.empty()) {
            out += ",\"want\":\"";
            out += json_escape(e.want);
            out += "\"";
        }
        if (!e.hint.empty()) {
            out += ",\"hint\":\"";
            out += json_escape(e.hint);
            out += "\"";
        }
        out.push_back('}');
    }
    out += "]";
    if (omitted_count > 0) {
        out += ",\"omitted\":";
        out += std::to_string(omitted_count);
    }
    out += "}";
    return out;
}

} // namespace cai
