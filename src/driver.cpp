#include "driver.h"
#include "codegen.h"
#include "diag.h"
#include "lexer.h"
#include "module_loader.h"
#include "parser.h"
#include "proc_runner.h"
#include "sema.h"
#include "toolchain.h"

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <ostream>
#include <sstream>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

namespace cai {

namespace {

bool read_file_utf8_path(const std::filesystem::path& path, std::string& content) {
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        return false;
    }
    std::ostringstream ss;
    ss << in.rdbuf();
    content = ss.str();
    return true;
}

bool write_file_utf8_path(const std::filesystem::path& path, std::string_view content) {
    std::ofstream out(path, std::ios::binary);
    if (!out) {
        return false;
    }
    out.write(content.data(), static_cast<std::streamsize>(content.size()));
    return static_cast<bool>(out);
}

std::filesystem::path resolve_include_root(const std::filesystem::path& input_fs_path) {
    std::error_code ec;
    std::filesystem::path canon = std::filesystem::weakly_canonical(input_fs_path, ec);
    if (ec || canon.empty()) {
        ec.clear();
        canon = std::filesystem::absolute(input_fs_path, ec);
    }
    std::filesystem::path root = canon.parent_path();
    if (root.empty()) {
        ec.clear();
        root = std::filesystem::current_path(ec);
    }
    return root;
}

std::size_t valid_utf8_seq_len_local(std::string_view text, std::size_t pos) noexcept {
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

std::string truncate_got_utf8(std::string_view text, std::size_t max_bytes = 64) {
    if (text.size() <= max_bytes) {
        return std::string(text);
    }
    std::size_t cut = 0;
    while (cut < text.size()) {
        const std::size_t step = valid_utf8_seq_len_local(text, cut);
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

void append_json_errors(std::string& out, const DiagBag& diags) {
    constexpr std::size_t kMaxAiJsonErrors = 5;
    const auto& errors = diags.errors();
    const std::size_t emit_count =
        errors.size() < kMaxAiJsonErrors ? errors.size() : kMaxAiJsonErrors;
    const std::size_t omitted_count = errors.size() - emit_count;

    out += ",\"err\":[";
    for (std::size_t i = 0; i < emit_count; ++i) {
        if (i > 0) {
            out.push_back(',');
        }
        const auto& e = errors[i];
        out += "{\"code\":\"";
        out += DiagBag::json_escape(e.code);
        if (!e.file.empty()) {
            out += "\",\"file\":\"";
            out += DiagBag::json_escape(e.file);
        }
        out += "\",\"line\":";
        out += std::to_string(e.line);
        out += ",\"col\":";
        out += std::to_string(e.col);
        if (!e.got.empty()) {
            out += ",\"got\":\"";
            out += DiagBag::json_escape(truncate_got_utf8(e.got));
            out += "\"";
        }
        if (!e.want.empty()) {
            out += ",\"want\":\"";
            out += DiagBag::json_escape(e.want);
            out += "\"";
        }
        if (!e.hint.empty()) {
            out += ",\"hint\":\"";
            out += DiagBag::json_escape(e.hint);
            out += "\"";
        }
        out.push_back('}');
    }
    out += "]";
    if (omitted_count > 0) {
        out += ",\"omitted\":";
        out += std::to_string(omitted_count);
    }
}

std::string format_test_ai_json(const DiagBag& diags,
                                double elapsed_ms,
                                std::size_t total_tests,
                                std::size_t passed_tests,
                                std::size_t failed_tests) {
    char ms_buf[32];
    std::snprintf(ms_buf, sizeof(ms_buf), "%.3f", elapsed_ms < 0.0 ? 0.0 : elapsed_ms);

    const bool ok = !diags.has_errors() && (failed_tests == 0);
    std::string out;
    out.reserve(160 + diags.size() * 128);
    out += "{\"ok\":";
    out += ok ? "true" : "false";
    out += ",\"ms\":";
    out += ms_buf;
    out += ",\"tests\":";
    out += std::to_string(total_tests);
    out += ",\"passed\":";
    out += std::to_string(passed_tests);
    out += ",\"failed\":";
    out += std::to_string(failed_tests);
    if (!ok && diags.has_errors()) {
        append_json_errors(out, diags);
    }
    out.push_back('}');
    return out;
}

std::string format_build_ok_ai_json(double elapsed_ms, std::string_view out_path_utf8) {
    char ms_buf[32];
    std::snprintf(ms_buf, sizeof(ms_buf), "%.3f", elapsed_ms < 0.0 ? 0.0 : elapsed_ms);

    std::string out;
    out.reserve(96 + out_path_utf8.size());
    out += "{\"ok\":true,\"ms\":";
    out += ms_buf;
    out += ",\"out\":\"";
    out += DiagBag::json_escape(out_path_utf8);
    out += "\"}";
    return out;
}

void emit_failure(const DriverOptions& opts,
                  const DiagBag& diags,
                  double elapsed_ms,
                  std::ostream& out_stream,
                  std::ostream& err_stream) {
    if (opts.ai_json) {
        out_stream << diags.format_ai_json(elapsed_ms) << "\n";
    } else {
        err_stream << diags.format_human(opts.input_path);
    }
}

bool load_and_verify_program(const std::string& input_path_utf8,
                             DiagBag& diags,
                             Program& program_out) {
    const std::filesystem::path input_fs = utf8_to_path(input_path_utf8);
    std::string source;
    if (!read_file_utf8_path(input_fs, source)) {
        diags.report("E_IO", 1, 1, input_path_utf8, "readable .cai file", "could not open input file");
        return false;
    }

    Lexer lexer(source, diags);
    const auto tokens = lexer.tokenize();
    if (diags.has_errors()) {
        return false;
    }

    Parser parser(tokens, diags);
    program_out = parser.parse_program();
    if (diags.has_errors()) {
        return false;
    }

    SemanticAnalyzer sema(diags);
    if (program_out.imports.empty()) {
        (void)sema.analyze(program_out);
    } else {
        std::vector<LoadedModule> modules;
        ModuleLoader loader(diags);
        if (loader.load(input_path_utf8, modules)) {
            Program merged;
            (void)sema.analyze_modules(modules, merged);
            program_out = std::move(merged);
        }
    }
    return !diags.has_errors();
}

double elapsed_millis(std::chrono::steady_clock::time_point start) noexcept {
    const auto end = std::chrono::steady_clock::now();
    return std::chrono::duration<double, std::milli>(end - start).count();
}

int find_first_decl_line(const Program& program) noexcept {
    if (!program.functions.empty()) {
        return program.functions.front().line;
    }
    if (!program.types.empty()) {
        return program.types.front().line;
    }
    if (!program.externs.empty()) {
        return program.externs.front().line;
    }
    if (!program.tests.empty()) {
        return program.tests.front().line;
    }
    return 1;
}

} // namespace

int run_test_command(const DriverOptions& opts, std::ostream& out_stream, std::ostream& err_stream) {
    const auto t_start = std::chrono::steady_clock::now();
    DiagBag diags;
    Program program;

    if (!load_and_verify_program(opts.input_path, diags, program)) {
        emit_failure(opts, diags, elapsed_millis(t_start), out_stream, err_stream);
        return EXIT_FAILURE;
    }

    const std::size_t total_tests = program.tests.size();
    if (total_tests == 0) {
        const double ms = elapsed_millis(t_start);
        if (opts.ai_json) {
            out_stream << format_test_ai_json(diags, ms, 0, 0, 0) << "\n";
        } else {
            out_stream << opts.input_path << ": 0 tests (ok)\n";
        }
        return EXIT_SUCCESS;
    }

    std::string toolchain_err;
    auto toolchain = discover_cpp_toolchain(opts.cxx_override, toolchain_err);
    if (!toolchain) {
        diags.report("E_TOOLCHAIN", 1, 1,
                     opts.cxx_override.empty() ? "host PATH" : opts.cxx_override,
                     "C++20 compiler",
                     toolchain_err);
        emit_failure(opts, diags, elapsed_millis(t_start), out_stream, err_stream);
        return EXIT_FAILURE;
    }

    ScopedTempDir temp_dir;
    if (!temp_dir.ok()) {
        diags.report("E_IO", 1, 1, "temp_dir", "writable temporary directory", temp_dir.error());
        emit_failure(opts, diags, elapsed_millis(t_start), out_stream, err_stream);
        return EXIT_FAILURE;
    }

    CppCodeGenerator codegen;
    CodegenOptions cg_opts;
    cg_opts.emit_test_main = true;
    const std::string cpp_code = codegen.generate(program, cg_opts);

    const std::filesystem::path cpp_file = temp_dir.path() / utf8_to_path("module.cpp");
    if (!write_file_utf8_path(cpp_file, cpp_code)) {
        diags.report("E_IO", 1, 1, path_to_utf8(cpp_file), "writable .cpp file",
                     "failed to write generated C++20 source to temporary directory");
        emit_failure(opts, diags, elapsed_millis(t_start), out_stream, err_stream);
        return EXIT_FAILURE;
    }

#ifdef _WIN32
    const std::filesystem::path test_exe = temp_dir.path() / utf8_to_path("cai_test_runner.exe");
#else
    const std::filesystem::path test_exe = temp_dir.path() / utf8_to_path("cai_test_runner");
#endif

    const std::filesystem::path include_root = resolve_include_root(utf8_to_path(opts.input_path));
    const BuildProfile profile =
        (opts.opt_mode == OptMode::Release) ? BuildProfile::Release : BuildProfile::TestDebug;

    const CppCompileResult comp =
        compile_cpp_tu(*toolchain, cpp_file, temp_dir.path(), test_exe, include_root, profile);
    if (!comp.ok) {
        diags.report("E_CPP", 1, 1, "C++20 compilation", "clean C++20 build",
                     "C++20 compilation of transpiled module failed: " + comp.scrubbed_log);
        emit_failure(opts, diags, elapsed_millis(t_start), out_stream, err_stream);
        return EXIT_FAILURE;
    }

    ProcessSpec run_spec;
    run_spec.executable = test_exe;
    run_spec.cwd = include_root;
    run_spec.inherit_stdio = false;
    const ProcessResult run_res = run_process(run_spec);

    std::vector<bool> seen_failed(total_tests + 1, false);
    std::size_t parsed_failed = 0;

    if (!run_res.launched) {
        parsed_failed = 1;
        diags.report("E_TEST", program.tests[0].line, program.tests[0].col,
                     "launch failure", "exit 0",
                     "failed to execute compiled test binary: " + run_res.launch_error);
    } else {
        std::string_view err_sv(run_res.stderr_text);
        std::size_t pos = 0;
        constexpr std::string_view kFailPrefix = "[FAIL] test #";
        while (pos <= err_sv.size()) {
            const std::size_t nl = err_sv.find('\n', pos);
            std::string_view line =
                (nl == std::string_view::npos) ? err_sv.substr(pos) : err_sv.substr(pos, nl - pos);
            if (!line.empty() && line.back() == '\r') {
                line.remove_suffix(1);
            }
            if (line.starts_with(kFailPrefix)) {
                std::size_t idx_pos = kFailPrefix.size();
                std::size_t test_num = 0;
                bool has_digits = false;
                bool overflow = false;
                while (idx_pos < line.size() && line[idx_pos] >= '0' && line[idx_pos] <= '9') {
                    has_digits = true;
                    const std::size_t digit = static_cast<std::size_t>(line[idx_pos] - '0');
                    if (test_num > (total_tests - digit) / 10) {
                        overflow = true;
                    } else {
                        test_num = test_num * 10 + digit;
                    }
                    ++idx_pos;
                }

                if (has_digits && !overflow && test_num >= 1 && test_num <= total_tests &&
                    !seen_failed[test_num]) {
                    seen_failed[test_num] = true;
                    ++parsed_failed;
                    const TestDecl& tdecl = program.tests[test_num - 1];
                    const std::size_t threw_pos = line.find(" threw: ", idx_pos);
                    if (threw_pos != std::string_view::npos) {
                        const std::string_view raw_what = line.substr(threw_pos + 8);
                        const std::string clean_what = scrub_cpp_compiler_output(
                            raw_what, cpp_file, temp_dir.path(), include_root, /*max_bytes=*/240);
                        diags.report("E_TEST", tdecl.line, tdecl.col,
                                     "exception", "test pass",
                                     "test #" + std::to_string(test_num) + " threw: " + clean_what);
                    } else {
                        diags.report("E_TEST", tdecl.line, tdecl.col,
                                     "false", "true",
                                     "test #" + std::to_string(test_num) + " assertion failed");
                    }
                }
            }
            if (nl == std::string_view::npos) {
                break;
            }
            pos = nl + 1;
        }

        // Safeguard #3: abnormal termination without [FAIL] lines (crash, abort, exit(1))
        // must always record failed >= 1 and a non-empty E_TEST diagnostic.
        if (run_res.exit_code != 0 && parsed_failed == 0) {
            parsed_failed = 1;
            const std::string_view raw_tail =
                !run_res.stderr_text.empty() ? std::string_view(run_res.stderr_text)
                                             : std::string_view(run_res.stdout_text);
            const std::string clean_tail = scrub_cpp_compiler_output(
                raw_tail, cpp_file, temp_dir.path(), include_root, /*max_bytes=*/240);
            std::string hint =
                "test runner terminated abnormally with exit code " + std::to_string(run_res.exit_code);
            if (!clean_tail.empty()) {
                hint += ": " + clean_tail;
            }
            diags.report("E_TEST", program.tests[0].line, program.tests[0].col,
                         "exit " + std::to_string(run_res.exit_code), "exit 0",
                         std::move(hint));
        }
    }

    const double total_ms = elapsed_millis(t_start);
    const std::size_t failed_tests = parsed_failed;
    const std::size_t passed_tests =
        (failed_tests <= total_tests) ? (total_tests - failed_tests) : 0;

    if (failed_tests == 0 && !diags.has_errors()) {
        if (opts.ai_json) {
            out_stream << format_test_ai_json(diags, total_ms, total_tests, passed_tests, 0) << "\n";
        } else {
            char ms_buf[32];
            std::snprintf(ms_buf, sizeof(ms_buf), "%.1f", total_ms);
            out_stream << opts.input_path << ": " << passed_tests << "/" << total_tests
                       << " tests passed (" << ms_buf << " ms)\n";
        }
        return EXIT_SUCCESS;
    }

    if (opts.ai_json) {
        out_stream << format_test_ai_json(diags, total_ms, total_tests, passed_tests, failed_tests) << "\n";
    } else {
        if (!run_res.stderr_text.empty()) {
            const std::string clean_err = scrub_cpp_compiler_output(
                run_res.stderr_text, cpp_file, temp_dir.path(), include_root, /*max_bytes=*/4096);
            if (!clean_err.empty()) {
                err_stream << clean_err << "\n";
            }
        } else {
            err_stream << diags.format_human(opts.input_path);
        }
        err_stream << opts.input_path << ": " << failed_tests << "/" << total_tests
                   << " tests failed\n";
    }
    return EXIT_FAILURE;
}

int run_build_command(const DriverOptions& opts, std::ostream& out_stream, std::ostream& err_stream) {
    const auto t_start = std::chrono::steady_clock::now();
    DiagBag diags;
    Program program;

    if (!load_and_verify_program(opts.input_path, diags, program)) {
        emit_failure(opts, diags, elapsed_millis(t_start), out_stream, err_stream);
        return EXIT_FAILURE;
    }

    if (!program.has_cli_main) {
        diags.report("E_MAIN", find_first_decl_line(program), 1,
                     "library module (no fn main)", "fn main(args:[str])int",
                     "executable build requires 'fn main(args:[str])int' in the root module "
                     "(use 'cai test' to run unit tests or 'cai cpp' to transpile a library)");
        emit_failure(opts, diags, elapsed_millis(t_start), out_stream, err_stream);
        return EXIT_FAILURE;
    }

    // Safeguard #2a: resolve output_exe to an absolute path relative to caller's CWD
    // BEFORE compiling inside ScopedTempDir, and reject directory paths cleanly.
    std::error_code ec;
    std::filesystem::path output_exe;
    if (opts.output_path.empty()) {
        std::filesystem::path stem = utf8_to_path(opts.input_path).stem();
        if (stem.empty()) {
            stem = utf8_to_path("app");
        }
        output_exe = stem;
#ifdef _WIN32
        output_exe += ".exe";
#endif
    } else {
        if (opts.output_path.back() == '/' || opts.output_path.back() == '\\') {
            diags.report("E_IO", 1, 1, opts.output_path, "output executable file path",
                         "'-o' points to a directory; specify an output binary filename");
            emit_failure(opts, diags, elapsed_millis(t_start), out_stream, err_stream);
            return EXIT_FAILURE;
        }
        output_exe = utf8_to_path(opts.output_path);
        if (std::filesystem::exists(output_exe, ec) && std::filesystem::is_directory(output_exe, ec)) {
            diags.report("E_IO", 1, 1, opts.output_path, "output executable file path",
                         "'-o' points to an existing directory; specify an output binary filename");
            emit_failure(opts, diags, elapsed_millis(t_start), out_stream, err_stream);
            return EXIT_FAILURE;
        }
#ifdef _WIN32
        if (!output_exe.has_extension()) {
            output_exe += ".exe";
        }
#endif
    }

    ec.clear();
    output_exe = std::filesystem::absolute(output_exe, ec);
    if (ec || output_exe.empty()) {
        diags.report("E_IO", 1, 1, opts.output_path, "valid output path",
                     "failed to resolve absolute output path");
        emit_failure(opts, diags, elapsed_millis(t_start), out_stream, err_stream);
        return EXIT_FAILURE;
    }
    ec.clear();
    if (std::filesystem::exists(output_exe, ec) && std::filesystem::is_directory(output_exe, ec)) {
        diags.report("E_IO", 1, 1, path_to_utf8(output_exe), "output executable file path",
                     "output path resolves to an existing directory; specify a binary filename");
        emit_failure(opts, diags, elapsed_millis(t_start), out_stream, err_stream);
        return EXIT_FAILURE;
    }

    if (output_exe.has_parent_path()) {
        ec.clear();
        std::filesystem::create_directories(output_exe.parent_path(), ec);
        if (ec) {
            diags.report("E_IO", 1, 1, path_to_utf8(output_exe.parent_path()), "writable output directory",
                         "could not create output directory: " + ec.message());
            emit_failure(opts, diags, elapsed_millis(t_start), out_stream, err_stream);
            return EXIT_FAILURE;
        }
    }

    std::string toolchain_err;
    auto toolchain = discover_cpp_toolchain(opts.cxx_override, toolchain_err);
    if (!toolchain) {
        diags.report("E_TOOLCHAIN", 1, 1,
                     opts.cxx_override.empty() ? "host PATH" : opts.cxx_override,
                     "C++20 compiler",
                     toolchain_err);
        emit_failure(opts, diags, elapsed_millis(t_start), out_stream, err_stream);
        return EXIT_FAILURE;
    }

    ScopedTempDir temp_dir;
    if (!temp_dir.ok()) {
        diags.report("E_IO", 1, 1, "temp_dir", "writable temporary directory", temp_dir.error());
        emit_failure(opts, diags, elapsed_millis(t_start), out_stream, err_stream);
        return EXIT_FAILURE;
    }

    CppCodeGenerator codegen;
    CodegenOptions cg_opts;
    cg_opts.emit_test_main = false;
    const std::string cpp_code = codegen.generate(program, cg_opts);

    const std::filesystem::path cpp_file = temp_dir.path() / utf8_to_path("module.cpp");
    if (!write_file_utf8_path(cpp_file, cpp_code)) {
        diags.report("E_IO", 1, 1, path_to_utf8(cpp_file), "writable .cpp file",
                     "failed to write generated C++20 source to temporary directory");
        emit_failure(opts, diags, elapsed_millis(t_start), out_stream, err_stream);
        return EXIT_FAILURE;
    }

    const std::filesystem::path include_root = resolve_include_root(utf8_to_path(opts.input_path));
    const BuildProfile profile =
        (opts.opt_mode == OptMode::Debug) ? BuildProfile::BuildDebug : BuildProfile::Release;

    const CppCompileResult comp =
        compile_cpp_tu(*toolchain, cpp_file, temp_dir.path(), output_exe, include_root, profile);
    if (!comp.ok) {
        diags.report("E_CPP", 1, 1, "C++20 compilation", "clean C++20 build",
                     "C++20 compilation of transpiled module failed: " + comp.scrubbed_log);
        emit_failure(opts, diags, elapsed_millis(t_start), out_stream, err_stream);
        return EXIT_FAILURE;
    }

    const double total_ms = elapsed_millis(t_start);
    const std::string out_u8 = path_to_utf8(output_exe);
    if (opts.ai_json) {
        out_stream << format_build_ok_ai_json(total_ms, out_u8) << "\n";
    } else {
        out_stream << opts.input_path << " -> " << out_u8 << "\n";
    }
    return EXIT_SUCCESS;
}

int run_run_command(const DriverOptions& opts, std::ostream& out_stream, std::ostream& err_stream) {
    (void)out_stream;
    DiagBag diags;
    Program program;

    if (!load_and_verify_program(opts.input_path, diags, program)) {
        err_stream << diags.format_human(opts.input_path);
        return EXIT_FAILURE;
    }

    if (!program.has_cli_main) {
        diags.report("E_MAIN", find_first_decl_line(program), 1,
                     "library module (no fn main)", "fn main(args:[str])int",
                     "'cai run' requires 'fn main(args:[str])int' in the root module "
                     "(use 'cai test' to run unit tests)");
        err_stream << diags.format_human(opts.input_path);
        return EXIT_FAILURE;
    }

    std::string toolchain_err;
    auto toolchain = discover_cpp_toolchain(opts.cxx_override, toolchain_err);
    if (!toolchain) {
        diags.report("E_TOOLCHAIN", 1, 1,
                     opts.cxx_override.empty() ? "host PATH" : opts.cxx_override,
                     "C++20 compiler",
                     toolchain_err);
        err_stream << diags.format_human(opts.input_path);
        return EXIT_FAILURE;
    }

    ScopedTempDir temp_dir;
    if (!temp_dir.ok()) {
        diags.report("E_IO", 1, 1, "temp_dir", "writable temporary directory", temp_dir.error());
        err_stream << diags.format_human(opts.input_path);
        return EXIT_FAILURE;
    }

    CppCodeGenerator codegen;
    CodegenOptions cg_opts;
    cg_opts.emit_test_main = false;
    const std::string cpp_code = codegen.generate(program, cg_opts);

    const std::filesystem::path cpp_file = temp_dir.path() / utf8_to_path("module.cpp");
    if (!write_file_utf8_path(cpp_file, cpp_code)) {
        diags.report("E_IO", 1, 1, path_to_utf8(cpp_file), "writable .cpp file",
                     "failed to write generated C++20 source to temporary directory");
        err_stream << diags.format_human(opts.input_path);
        return EXIT_FAILURE;
    }

#ifdef _WIN32
    const std::filesystem::path run_exe = temp_dir.path() / utf8_to_path("cai_run_app.exe");
#else
    const std::filesystem::path run_exe = temp_dir.path() / utf8_to_path("cai_run_app");
#endif

    const std::filesystem::path include_root = resolve_include_root(utf8_to_path(opts.input_path));
    const BuildProfile profile =
        (opts.opt_mode == OptMode::Debug) ? BuildProfile::TestDebug : BuildProfile::Release;

    const CppCompileResult comp =
        compile_cpp_tu(*toolchain, cpp_file, temp_dir.path(), run_exe, include_root, profile);
    if (!comp.ok) {
        diags.report("E_CPP", 1, 1, "C++20 compilation", "clean C++20 build",
                     "C++20 compilation of transpiled module failed: " + comp.scrubbed_log);
        err_stream << diags.format_human(opts.input_path);
        return EXIT_FAILURE;
    }

    ProcessSpec run_spec;
    run_spec.executable = run_exe;
    run_spec.args = opts.run_args;
    run_spec.inherit_stdio = true; // Direct console/pipe inheritance in caller's CWD
    const ProcessResult run_res = run_process(run_spec);
    if (!run_res.launched) {
        diags.report("E_IO", 1, 1, path_to_utf8(run_exe), "runnable binary",
                     "failed to execute compiled binary: " + run_res.launch_error);
        err_stream << diags.format_human(opts.input_path);
        return EXIT_FAILURE;
    }

    return run_res.exit_code;
}

} // namespace cai
