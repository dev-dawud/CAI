#include "codegen.h"
#include "diag.h"
#include "lexer.h"
#include "module_loader.h"
#include "parser.h"
#include "sema.h"

#include <chrono>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <string_view>

namespace {

void print_usage() {
    std::cout
        << "CAI v0.5.0 - AI-Native Verifier & Loop-Fusing C++20 Transpiler\n\n"
        << "Usage:\n"
        << "  cai check <file.cai> [--ai-json]\n"
        << "  cai cpp   <file.cai> [-o <output.cpp>] [--with-tests] [--ai-json]\n"
        << "  cai --version | --help\n";
}

bool read_file_text(const std::string& path, std::string& content) {
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        return false;
    }
    std::ostringstream ss;
    ss << in.rdbuf();
    content = ss.str();
    return true;
}

bool write_file_text(const std::string& path, const std::string& content) {
    std::ofstream out(path, std::ios::binary);
    if (!out) {
        return false;
    }
    out << content;
    return static_cast<bool>(out);
}

} // namespace

int main(int argc, char* argv[]) {
    if (argc < 2) {
        print_usage();
        return EXIT_FAILURE;
    }

    const std::string_view cmd = argv[1];
    if (cmd == "--help" || cmd == "-h") {
        print_usage();
        return EXIT_SUCCESS;
    }
    if (cmd == "--version" || cmd == "-v") {
        std::cout << "cai 0.5.0\n";
        return EXIT_SUCCESS;
    }

    if (cmd != "check" && cmd != "cpp") {
        std::cerr << "error: unknown command '" << cmd << "'\n";
        print_usage();
        return EXIT_FAILURE;
    }

    std::string input_path;
    std::string output_path;
    bool ai_json = false;
    bool with_tests = false;

    for (int i = 2; i < argc; ++i) {
        const std::string_view arg = argv[i];
        if (arg == "--ai-json") {
            ai_json = true;
        } else if (arg == "--with-tests") {
            with_tests = true;
        } else if (arg == "-o") {
            if (i + 1 >= argc) {
                std::cerr << "error: '-o' requires an output file path\n";
                return EXIT_FAILURE;
            }
            output_path = argv[++i];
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

    if (cmd == "check") {
        if (ai_json) {
            std::cout << diags.format_ai_json(elapsed_ms) << "\n";
        } else if (diags.has_errors()) {
            std::cerr << diags.format_human(input_path);
        } else {
            std::cout << diags.format_human(input_path);
        }
        return diags.has_errors() ? EXIT_FAILURE : EXIT_SUCCESS;
    }

    // cmd == "cpp"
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
