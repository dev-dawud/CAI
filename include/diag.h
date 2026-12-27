#pragma once

#include <string>
#include <string_view>
#include <vector>

namespace cai {

struct Diagnostic {
    std::string code;   // e.g. "E_LEX", "E_SYNTAX", "E_TYPE", "E_NAME", "E_ARITY", "E_PIPE", "E_MATCH", "E_IMPORT"
    std::string file;   // Non-empty for diagnostics originating in an imported module
    int line = 1;
    int col = 1;
    std::string got;
    std::string want;
    std::string hint;
};

class DiagBag {
public:
    void set_default_file(std::string file) { default_file_ = std::move(file); }
    [[nodiscard]] const std::string& default_file() const noexcept { return default_file_; }

    void report(std::string code,
                int line,
                int col,
                std::string got = "",
                std::string want = "",
                std::string hint = "");

    void report_in_file(std::string file,
                        std::string code,
                        int line,
                        int col,
                        std::string got = "",
                        std::string want = "",
                        std::string hint = "");

    [[nodiscard]] bool has_errors() const noexcept { return !errors_.empty(); }
    [[nodiscard]] std::size_t size() const noexcept { return errors_.size(); }
    [[nodiscard]] const std::vector<Diagnostic>& errors() const noexcept { return errors_; }

    [[nodiscard]] std::string format_human(std::string_view filename) const;
    [[nodiscard]] std::string format_ai_json(double elapsed_ms) const;

    static std::string json_escape(std::string_view text);

private:
    std::string default_file_;
    std::vector<Diagnostic> errors_;
};

} // namespace cai
