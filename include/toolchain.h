#pragma once

#include <cstddef>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace cai {

enum class CompilerKind {
    Msvc,
    ClangCl,
    GccLike,
};

enum class BuildProfile {
    TestDebug,  // Fast unoptimized compile (/Od without /Zi, -O0) for ephemeral test runs
    BuildDebug, // Unoptimized compile with embedded debug info (/Od /Z7, -O0 -g) for cai build --debug
    Release,    // Optimized compile (/O2 /DNDEBUG, -O2 -DNDEBUG)
};

struct CppToolchain {
    CompilerKind kind = CompilerKind::GccLike;
    std::filesystem::path compiler;
    std::vector<std::pair<std::string, std::string>> env; // Non-empty when captured from vcvars64.bat
};

struct CppCompileResult {
    bool ok = false;
    std::string scrubbed_log;
};

// Classifies a compiler binary filename into Msvc, ClangCl, or GccLike.
[[nodiscard]] CompilerKind classify_compiler_kind(const std::filesystem::path& compiler_path) noexcept;

// Parses `set` environment lines ("KEY=VALUE"), skipping blank lines and Windows hidden
// drive-directory entries starting with '=' (e.g. "=C:=C:\...").
[[nodiscard]] std::vector<std::pair<std::string, std::string>> parse_env_lines(std::string_view text);

// Normalizes raw compiler output to valid UTF-8, strips temp/root directory prefixes,
// removes cl.exe's echoed filename line, and truncates on a UTF-8 codepoint boundary.
[[nodiscard]] std::string scrub_cpp_compiler_output(std::string_view raw_output,
                                                    const std::filesystem::path& cpp_file,
                                                    const std::filesystem::path& temp_dir,
                                                    const std::filesystem::path& include_root,
                                                    std::size_t max_bytes = 600);

// Discovers a host C++20 compiler (--cxx override -> CAI_CXX env -> host auto-discovery).
// On failure, returns std::nullopt and writes an actionable hint into err_out.
[[nodiscard]] std::optional<CppToolchain> discover_cpp_toolchain(std::string_view cxx_override,
                                                                 std::string& err_out);

// Compiles a generated C++20 translation unit into an executable binary without invoking a shell.
// Caller must pass an absolute path for output_exe.
[[nodiscard]] CppCompileResult compile_cpp_tu(const CppToolchain& toolchain,
                                              const std::filesystem::path& cpp_file,
                                              const std::filesystem::path& temp_dir,
                                              const std::filesystem::path& output_exe,
                                              const std::filesystem::path& include_root,
                                              BuildProfile profile);

} // namespace cai
