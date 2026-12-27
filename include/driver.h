#pragma once

#include <iosfwd>
#include <string>
#include <vector>

namespace cai {

enum class OptMode {
    Default,
    Debug,
    Release,
};

struct DriverOptions {
    std::string input_path;
    std::string output_path;            // -o <bin> for `cai build`
    std::string cxx_override;           // --cxx <compiler>
    OptMode opt_mode = OptMode::Default;
    bool ai_json = false;               // --ai-json for `cai test` and `cai build`
    std::vector<std::string> run_args;  // arguments after `--` for `cai run`
};

// Verifies, compiles `--with-tests` in an isolated ScopedTempDir, and executes all root `test` cases.
// Returns EXIT_SUCCESS (0) iff static verification, C++20 compilation, and all tests succeed.
int run_test_command(const DriverOptions& opts, std::ostream& out_stream, std::ostream& err_stream);

// Verifies (requiring root `fn main(args:[str])int`), compiles in an isolated ScopedTempDir,
// and emits a standalone native executable at the resolved `-o` path (or `./<stem>[.exe]`).
int run_build_command(const DriverOptions& opts, std::ostream& out_stream, std::ostream& err_stream);

// Verifies (requiring root `fn main(args:[str])int`), compiles into an isolated ScopedTempDir,
// executes the binary with inherited stdio and verbatim `run_args`, and returns the program's exit code.
int run_run_command(const DriverOptions& opts, std::ostream& out_stream, std::ostream& err_stream);

} // namespace cai
