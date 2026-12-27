#pragma once

#include <filesystem>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace cai {

struct ProcessSpec {
    std::filesystem::path executable;
    std::vector<std::string> args;                       // argv[1..N], UTF-8
    std::filesystem::path cwd;                           // empty => inherit current working directory
    std::vector<std::pair<std::string, std::string>> env; // empty => inherit parent environment; non-empty => full child env
    bool inherit_stdio = false;                          // true => direct stdin/stdout/stderr inheritance (cai run)
};

struct ProcessResult {
    bool launched = false;
    int exit_code = -1;
    std::string stdout_text;
    std::string stderr_text;
    std::string launch_error;
};

// Codepage-safe UTF-8 <-> std::filesystem::path conversions (never uses ACP .string() on Windows).
[[nodiscard]] std::string path_to_utf8(const std::filesystem::path& p);
[[nodiscard]] std::filesystem::path utf8_to_path(std::string_view utf8);

// Exact MSVCRT / CommandLineToArgvW-inverse quoting for Win32 CreateProcessW command lines.
// Exposed on all platforms for deterministic unit testing.
[[nodiscard]] std::wstring quote_win32_arg_wide(std::wstring_view arg);

// Resolves an executable path or bare command name (e.g. "clang++", "cl.exe") to a full path on disk,
// consulting env_override's PATH/PATHEXT if provided, or the current process environment otherwise.
// Returns an empty path if not found.
[[nodiscard]] std::filesystem::path resolve_executable_path(
    const std::filesystem::path& exe,
    const std::vector<std::pair<std::string, std::string>>& env_override = {});

// Spawns a child process directly via CreateProcessW (Windows) or fork+execvp (POSIX)
// with zero shell interpretation.
[[nodiscard]] ProcessResult run_process(const ProcessSpec& spec);

// RAII temporary directory wiped deterministically on scope exit without throwing exceptions.
class ScopedTempDir {
public:
    ScopedTempDir();
    ~ScopedTempDir() noexcept;

    ScopedTempDir(const ScopedTempDir&) = delete;
    ScopedTempDir& operator=(const ScopedTempDir&) = delete;

    [[nodiscard]] bool ok() const noexcept { return ok_; }
    [[nodiscard]] const std::filesystem::path& path() const noexcept { return dir_; }
    [[nodiscard]] const std::string& error() const noexcept { return error_; }

private:
    std::filesystem::path dir_;
    bool ok_ = false;
    std::string error_;
};

} // namespace cai
