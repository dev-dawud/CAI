#include "codegen.h"
#include "diag.h"
#include "driver.h"
#include "grammar_export.h"
#include "lexer.h"
#include "module_loader.h"
#include "parser.h"
#include "proc_runner.h"
#include "sema.h"

#include <chrono>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <fcntl.h>
#include <io.h>
#include <shellapi.h>
#endif

namespace {

void print_usage() {
    std::cout
        << "CAI v0.5.0 - AI-Native Verifier & Loop-Fusing C++20 Transpiler\n\n"
        << "Usage:\n"
        << "  cai check   <file.cai> [--ai-json]\n"
        << "  cai cpp     <file.cai> [-o <output.cpp>] [--with-tests] [--ai-json]\n"
        << "  cai test    <file.cai> [--ai-json] [--debug|--release] [--cxx <compiler>]\n"
        << "  cai build   <file.cai> [-o <bin>] [--release|--debug] [--cxx <compiler>] [--ai-json]\n"
        << "  cai run     <file.cai> [--release|--debug] [--cxx <compiler>] [-- <args>...]\n"
        << "  cai grammar (--gbnf | --lark) [-o <output>]\n"
        << "  cai --version | --help\n";
}

bool has_non_ascii(std::string_view s) noexcept {
    for (unsigned char c : s) {
        if (c >= 0x80u) {
            return true;
        }
    }
    return false;
}

bool read_file_text(const std::string& path, std::string& content) {
    std::ifstream in;
    if (has_non_ascii(path)) {
        in.open(cai::utf8_to_path(path), std::ios::binary);
    } else {
        in.open(path, std::ios::binary);
    }
    if (!in) {
        return false;
    }
    std::ostringstream ss;
    ss << in.rdbuf();
    content = ss.str();
    return true;
}

bool write_file_text(const std::string& path, std::string_view content) {
    std::ofstream out;
    if (has_non_ascii(path)) {
        out.open(cai::utf8_to_path(path), std::ios::binary);
    } else {
        out.open(path, std::ios::binary);
    }
    if (!out) {
        return false;
    }
    out.write(content.data(), static_cast<std::streamsize>(content.size()));
    return static_cast<bool>(out);
}

std::vector<std::string> collect_utf8_argv(int argc, char* argv[]) {
#ifdef _WIN32
    int wargc = 0;
    LPWSTR* wargv = ::CommandLineToArgvW(::GetCommandLineW(), &wargc);
    if (wargv != nullptr && wargc > 0) {
        std::vector<std::string> args;
        args.reserve(static_cast<std::size_t>(wargc));
        for (int i = 0; i < wargc; ++i) {
            const std::wstring_view wsv(wargv[i]);
            if (wsv.empty()) {
                args.emplace_back();
                continue;
            }
            const int needed = ::WideCharToMultiByte(
                CP_UTF8, 0, wsv.data(), static_cast<int>(wsv.size()), nullptr, 0, nullptr, nullptr);
            std::string u8(needed > 0 ? static_cast<std::size_t>(needed) : 0, '\0');
            if (needed > 0) {
                ::WideCharToMultiByte(
                    CP_UTF8, 0, wsv.data(), static_cast<int>(wsv.size()), u8.data(), needed, nullptr, nullptr);
            }
            args.push_back(std::move(u8));
        }
        ::LocalFree(wargv);
        return args;
    }
#endif
    std::vector<std::string> args;
    args.reserve(argc > 0 ? static_cast<std::size_t>(argc) : 0);
    for (int i = 0; i < argc; ++i) {
        args.emplace_back(argv[i] ? argv[i] : "");
    }
    return args;
}

int handle_grammar_cmd(const std::vector<std::string>& args) {
    bool want_gbnf = false;
    bool want_lark = false;
    std::string output_path;

    for (std::size_t i = 2; i < args.size(); ++i) {
        const std::string_view arg = args[i];
        if (arg == "--gbnf") {
            want_gbnf = true;
        } else if (arg == "--lark") {
            want_lark = true;
        } else if (arg == "-o") {
            if (i + 1 >= args.size()) {
                std::cerr << "error: '-o' requires an output file path\n";
                return EXIT_FAILURE;
            }
            output_path = args[++i];
        } else {
            std::cerr << "error: unknown option '" << arg << "' for 'cai grammar' (expected --gbnf or --lark)\n";
            return EXIT_FAILURE;
        }
    }

    if (want_gbnf == want_lark) {
        std::cerr << "error: 'cai grammar' requires exactly one format flag: '--gbnf' or '--lark'\n";
        return EXIT_FAILURE;
    }

    const std::string_view text = cai::export_cai_grammar(
        want_gbnf ? cai::GrammarFormat::Gbnf : cai::GrammarFormat::Lark);

    if (output_path.empty()) {
#ifdef _WIN32
        (void)_setmode(_fileno(stdout), _O_BINARY);
#endif
        std::cout << text;
    } else if (!write_file_text(output_path, text)) {
        std::cerr << "error: failed to write grammar output to '" << output_path << "'\n";
        return EXIT_FAILURE;
    }
    return EXIT_SUCCESS;
}

int handle_driver_cmd(std::string_view cmd, const std::vector<std::string>& args) {
    cai::DriverOptions opts;
    const bool is_test = (cmd == "test");
    const bool is_build = (cmd == "build");
    const bool is_run = (cmd == "run");

    std::size_t parse_limit = args.size();
    if (is_run) {
        for (std::size_t i = 2; i < args.size(); ++i) {
            if (args[i] == "--") {
                parse_limit = i;
                for (std::size_t j = i + 1; j < args.size(); ++j) {
                    opts.run_args.push_back(args[j]);
                }
                break;
            }
        }
    }

    for (std::size_t i = 2; i < parse_limit; ++i) {
        const std::string_view arg = args[i];
        if (arg == "--debug") {
            if (opts.opt_mode == cai::OptMode::Release) {
                std::cerr << "error: '--debug' and '--release' are mutually exclusive\n";
                return EXIT_FAILURE;
            }
            opts.opt_mode = cai::OptMode::Debug;
        } else if (arg == "--release") {
            if (opts.opt_mode == cai::OptMode::Debug) {
                std::cerr << "error: '--debug' and '--release' are mutually exclusive\n";
                return EXIT_FAILURE;
            }
            opts.opt_mode = cai::OptMode::Release;
        } else if (arg == "--cxx") {
            if (i + 1 >= parse_limit) {
                std::cerr << "error: '--cxx' requires a compiler path or name\n";
                return EXIT_FAILURE;
            }
            opts.cxx_override = args[++i];
        } else if (arg.starts_with("--cxx=")) {
            opts.cxx_override = std::string(arg.substr(6));
            if (opts.cxx_override.empty()) {
                std::cerr << "error: '--cxx=' requires a non-empty compiler path or name\n";
                return EXIT_FAILURE;
            }
        } else if ((is_test || is_build) && arg == "--ai-json") {
            opts.ai_json = true;
        } else if (is_build && arg == "-o") {
            if (i + 1 >= parse_limit) {
                std::cerr << "error: '-o' requires an output binary path\n";
                return EXIT_FAILURE;
            }
            opts.output_path = args[++i];
        } else if (!arg.empty() && arg[0] == '-') {
            std::cerr << "error: unknown option '" << arg << "' for 'cai " << cmd << "'";
            if (is_run) {
                std::cerr << " (pass arguments to 'fn main' after '--': cai run <file.cai> -- <args>...)";
            }
            std::cerr << "\n";
            return EXIT_FAILURE;
        } else if (opts.input_path.empty()) {
            opts.input_path = std::string(arg);
        } else {
            std::cerr << "error: unexpected positional argument '" << arg << "'";
            if (is_run) {
                std::cerr << " (pass arguments to 'fn main' after '--': cai run <file.cai> -- <args>...)";
            }
            std::cerr << "\n";
            return EXIT_FAILURE;
        }
    }

    if (opts.input_path.empty()) {
        std::cerr << "error: missing input .cai file\n";
        return EXIT_FAILURE;
    }

    if (is_test) {
        return cai::run_test_command(opts, std::cout, std::cerr);
    }
    if (is_build) {
        return cai::run_build_command(opts, std::cout, std::cerr);
    }
    return cai::run_run_command(opts, std::cout, std::cerr);
}

} // namespace

int main(int argc, char* argv[]) {
    if (argc < 2) {
        print_usage();
        return EXIT_FAILURE;
    }

    const std::string_view raw_cmd = argv[1];
    if (raw_cmd == "--help" || raw_cmd == "-h") {
        print_usage();
        return EXIT_SUCCESS;
    }
    if (raw_cmd == "--version" || raw_cmd == "-v") {
        std::cout << "cai 0.5.0\n";
        return EXIT_SUCCESS;
    }

    if (raw_cmd == "grammar") {
        return handle_grammar_cmd(collect_utf8_argv(argc, argv));
    }
    if (raw_cmd == "test" || raw_cmd == "build" || raw_cmd == "run") {
        return handle_driver_cmd(raw_cmd, collect_utf8_argv(argc, argv));
    }

    if (raw_cmd != "check" && raw_cmd != "cpp") {
        std::cerr << "error: unknown command '" << raw_cmd << "'\n";
        print_usage();
        return EXIT_FAILURE;
    }

    // Fast path for `cai check` and `cai cpp` (Safeguard #6: zero extra overhead on ASCII invocations)
    std::vector<std::string> utf8_args;
    bool need_utf8_argv = false;
    for (int i = 2; i < argc; ++i) {
        if (argv[i] && has_non_ascii(argv[i])) {
            need_utf8_argv = true;
            break;
        }
    }
    if (need_utf8_argv) {
        utf8_args = collect_utf8_argv(argc, argv);
    }
    const std::size_t arg_count = need_utf8_argv ? utf8_args.size() : static_cast<std::size_t>(argc);
    auto get_arg = [&](std::size_t idx) -> std::string_view {
        return need_utf8_argv ? std::string_view(utf8_args[idx]) : std::string_view(argv[idx]);
    };

    std::string input_path;
    std::string output_path;
    bool ai_json = false;
    bool with_tests = false;

    for (std::size_t i = 2; i < arg_count; ++i) {
        const std::string_view arg = get_arg(i);
        if (arg == "--ai-json") {
            ai_json = true;
        } else if (raw_cmd == "cpp" && arg == "--with-tests") {
            with_tests = true;
        } else if (raw_cmd == "cpp" && arg == "-o") {
            if (i + 1 >= arg_count) {
                std::cerr << "error: '-o' requires an output file path\n";
                return EXIT_FAILURE;
            }
            output_path = std::string(get_arg(++i));
        } else if (!arg.empty() && arg[0] == '-') {
            std::cerr << "error: unknown option '" << arg << "'\n";
            return EXIT_FAILURE;
        } else if (input_path.empty()) {
            input_path = std::string(arg);
        } else {
            std::cerr << "error: unexpected positional argument '" << arg << "'\n";
            return EXIT_FAILURE;
        }
    }

    if (input_path.empty()) {
        std::cerr << "error: missing input .cai file\n";
        return EXIT_FAILURE;
    }

    std::string source;
    if (!read_file_text(input_path, source)) {
        cai::DiagBag io_diag;
        io_diag.report("E_IO", 1, 1, input_path, "readable .cai file", "could not open input file");
        if (ai_json) {
            std::cout << io_diag.format_ai_json(0.0) << "\n";
        } else {
            std::cerr << io_diag.format_human(input_path);
        }
        return EXIT_FAILURE;
    }

    const auto t_start = std::chrono::steady_clock::now();

    cai::DiagBag diags;
    cai::Lexer lexer(source, diags);
    const auto tokens = lexer.tokenize();

    cai::Program program;
    if (!diags.has_errors()) {
        cai::Parser parser(tokens, diags);
        program = parser.parse_program();
    }
    if (!diags.has_errors()) {
        cai::SemanticAnalyzer sema(diags);
        if (program.imports.empty()) {
            (void)sema.analyze(program);
        } else {
            std::vector<cai::LoadedModule> modules;
            cai::ModuleLoader loader(diags);
            if (loader.load(input_path, modules)) {
                cai::Program merged;
                (void)sema.analyze_modules(modules, merged);
                program = std::move(merged);
            }
        }
    }

    const auto t_end = std::chrono::steady_clock::now();
    const double elapsed_ms =
        std::chrono::duration<double, std::milli>(t_end - t_start).count();

    if (raw_cmd == "check") {
        if (ai_json) {
            std::cout << diags.format_ai_json(elapsed_ms) << "\n";
        } else if (diags.has_errors()) {
            std::cerr << diags.format_human(input_path);
        } else {
            std::cout << diags.format_human(input_path);
        }
        return diags.has_errors() ? EXIT_FAILURE : EXIT_SUCCESS;
    }

    // raw_cmd == "cpp"
    if (diags.has_errors()) {
        if (ai_json) {
            std::cout << diags.format_ai_json(elapsed_ms) << "\n";
        } else {
            std::cerr << diags.format_human(input_path);
        }
        return EXIT_FAILURE;
    }

    cai::CppCodeGenerator codegen;
    cai::CodegenOptions opts;
    opts.emit_test_main = with_tests;
    const std::string cpp_code = codegen.generate(program, opts);

    if (output_path.empty()) {
        std::cout << cpp_code;
    } else if (!write_file_text(output_path, cpp_code)) {
        std::cerr << "error: failed to write generated C++20 output to '" << output_path << "'\n";
        return EXIT_FAILURE;
    }

    return EXIT_SUCCESS;
}
