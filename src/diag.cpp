#include "diag.h"

#include <cstdio>
#include <sstream>
#include <utility>

namespace cai {

void DiagBag::report(std::string code,
                     int line,
                     int col,
                     std::string got,
                     std::string want,
                     std::string hint) {
    errors_.push_back(Diagnostic{
        std::move(code),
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
    for (unsigned char ch : text) {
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
    }
    return out;
}

std::string DiagBag::format_human(std::string_view filename) const {
    if (errors_.empty()) {
        return std::string(filename) + ": ok\n";
    }
    std::ostringstream oss;
    for (const auto& err : errors_) {
        oss << filename << ":" << err.line << ":" << err.col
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
        out += "\",\"line\":";
        out += std::to_string(e.line);
        out += ",\"col\":";
        out += std::to_string(e.col);
        if (!e.got.empty()) {
            out += ",\"got\":\"";
            out += json_escape(e.got);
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
