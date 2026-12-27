#include "toolchain.h"
#include "proc_runner.h"

#include <algorithm>
#include <cstdlib>
#include <mutex>
#include <system_error>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace cai {

namespace {

std::string to_ascii_lower(std::string_view s) {
    std::string out;
    out.reserve(s.size());
    for (char c : s) {
        if (c >= 'A' && c <= 'Z') {
            out.push_back(static_cast<char>(c - 'A' + 'a'));
        } else {
            out.push_back(c);
        }
    }
    return out;
}

std::size_t valid_utf8_len(std::string_view text, std::size_t pos) noexcept {
    if (pos >= text.size()) {
        return 0;
    }
    const auto b0 = static_cast<unsigned char>(text[pos]);
    if (b0 == 0) {
        return 0;
    }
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

std::string normalize_to_valid_utf8(std::string_view raw) {
    std::string out;
    out.reserve(raw.size());
    for (std::size_t i = 0; i < raw.size();) {
        const std::size_t u8_len = valid_utf8_len(raw, i);
        if (u8_len > 0) {
            out.append(raw.substr(i, u8_len));
            i += u8_len;
            continue;
        }
        const char bad_byte = raw[i];
        ++i; // Strictly advance to guarantee termination on malformed/OEM bytes.
        if (bad_byte == '\0') {
            continue;
        }
#ifdef _WIN32
        wchar_t wch = L'\0';
        const int wlen = ::MultiByteToWideChar(::GetOEMCP(), 0, &bad_byte, 1, &wch, 1);
        if (wlen == 1 && wch != L'\0') {
            char u8_buf[8];
            const int clen = ::WideCharToMultiByte(CP_UTF8, 0, &wch, 1, u8_buf, sizeof(u8_buf), nullptr, nullptr);
            if (clen > 0) {
                out.append(u8_buf, static_cast<std::size_t>(clen));
                continue;
            }
        }
#endif
        out += "\xEF\xBF\xBD"; // U+FFFD replacement character
    }
    return out;
}

void replace_all_string(std::string& text, std::string_view needle, std::string_view replacement, bool case_insensitive) {
    if (needle.empty() || text.size() < needle.size()) {
        return;
    }
    std::size_t pos = 0;
    if (!case_insensitive) {
        while ((pos = text.find(needle, pos)) != std::string::npos) {
            text.replace(pos, needle.size(), replacement);
            pos += replacement.size();
        }
        return;
    }

    const std::string low_needle = to_ascii_lower(needle);
    while (pos + needle.size() <= text.size()) {
        std::string low_hay = to_ascii_lower(text);
        const std::size_t match = low_hay.find(low_needle, pos);
        if (match == std::string::npos) {
            break;
        }
        text.replace(match, needle.size(), replacement);
        pos = match + replacement.size();
    }
}

std::vector<std::string> path_spelling_variants(const std::filesystem::path& p, bool with_trailing_sep) {
    std::vector<std::string> out;
    if (p.empty()) {
        return out;
    }
    auto add_variants = [&](const std::filesystem::path& cand) {
        std::string u8 = path_to_utf8(cand);
        while (u8.size() > 1 && (u8.back() == '/' || u8.back() == '\\')) {
            u8.pop_back();
        }
        if (u8.empty()) {
            return;
        }
        std::string fwd = u8;
        std::replace(fwd.begin(), fwd.end(), '\\', '/');
        std::string bwd = u8;
        std::replace(bwd.begin(), bwd.end(), '/', '\\');
        if (with_trailing_sep) {
            out.push_back(bwd + "\\");
            out.push_back(fwd + "/");
        } else {
            out.push_back(bwd);
            out.push_back(fwd);
        }
    };

    add_variants(p);
    std::error_code ec;
    const auto canon = std::filesystem::weakly_canonical(p, ec);
    if (!ec && !canon.empty()) {
        add_variants(canon);
    }
    std::sort(out.begin(), out.end(), [](const std::string& a, const std::string& b) {
        return a.size() > b.size();
    });
    out.erase(std::unique(out.begin(), out.end()), out.end());
    return out;
}

std::string get_host_env_utf8(std::string_view name) {
#ifdef _WIN32
    std::wstring wname;
    wname.reserve(name.size());
    for (char c : name) {
        wname.push_back(static_cast<wchar_t>(static_cast<unsigned char>(c)));
    }
    const DWORD needed = ::GetEnvironmentVariableW(wname.c_str(), nullptr, 0);
    if (needed == 0) {
        return {};
    }
    std::wstring wval(needed - 1, L'\0');
    const DWORD written = ::GetEnvironmentVariableW(wname.c_str(), wval.data(), needed);
    if (written == 0) {
        return {};
    }
    wval.resize(written);
    const int u8_needed = ::WideCharToMultiByte(
        CP_UTF8, 0, wval.data(), static_cast<int>(wval.size()), nullptr, 0, nullptr, nullptr);
    if (u8_needed <= 0) {
        return {};
    }
    std::string out(static_cast<std::size_t>(u8_needed), '\0');
    ::WideCharToMultiByte(
        CP_UTF8, 0, wval.data(), static_cast<int>(wval.size()), out.data(), u8_needed, nullptr, nullptr);
    return out;
#else
    const std::string key(name);
    if (const char* v = std::getenv(key.c_str())) {
        return std::string(v);
    }
    return {};
#endif
}

#ifdef _WIN32

std::filesystem::path find_vcvars64_bat() {
    std::error_code ec;
    std::string pf86 = get_host_env_utf8("ProgramFiles(x86)");
    if (pf86.empty()) {
        pf86 = "C:\\Program Files (x86)";
    }
    const std::filesystem::path vswhere =
        utf8_to_path(pf86) / "Microsoft Visual Studio" / "Installer" / "vswhere.exe";
    if (std::filesystem::is_regular_file(vswhere, ec)) {
        ProcessSpec spec;
        spec.executable = vswhere;
        spec.args = {
            "-latest",
            "-products",
            "*",
            "-requires",
            "Microsoft.VisualStudio.Component.VC.Tools.x86.x64",
            "-property",
            "installationPath",
        };
        const ProcessResult res = run_process(spec);
        if (res.launched && res.exit_code == 0) {
            std::string install_dir = normalize_to_valid_utf8(res.stdout_text);
            while (!install_dir.empty() &&
                   (install_dir.back() == '\r' || install_dir.back() == '\n' || install_dir.back() == ' ')) {
                install_dir.pop_back();
            }
            if (!install_dir.empty()) {
                const std::filesystem::path cand =
                    utf8_to_path(install_dir) / "VC" / "Auxiliary" / "Build" / "vcvars64.bat";
                if (std::filesystem::is_regular_file(cand, ec)) {
                    return cand;
                }
            }
        }
    }

    std::string pf = get_host_env_utf8("ProgramFiles");
    if (pf.empty()) {
        pf = "C:\\Program Files";
    }
    const std::filesystem::path vs_root = utf8_to_path(pf) / "Microsoft Visual Studio";
    for (const char* ver : {"18", "2022"}) {
        for (const char* ed : {"Community", "Professional", "Enterprise", "BuildTools"}) {
            const std::filesystem::path cand =
                vs_root / ver / ed / "VC" / "Auxiliary" / "Build" / "vcvars64.bat";
            if (std::filesystem::is_regular_file(cand, ec)) {
                return cand;
            }
        }
    }
    return {};
}

std::vector<std::pair<std::string, std::string>> capture_vcvars64_env_uncached() {
    std::error_code ec;
    const std::filesystem::path vcvars = find_vcvars64_bat();
    if (vcvars.empty() || !std::filesystem::is_regular_file(vcvars, ec)) {
        return {};
    }
    const std::wstring vcvars_w = vcvars.wstring();
    // Safety invariant: verified system vcvars64.bat path must never contain double quotes.
    if (vcvars_w.find(L'"') != std::wstring::npos) {
        return {};
    }

    std::string comspec_u8 = get_host_env_utf8("ComSpec");
    if (comspec_u8.empty()) {
        comspec_u8 = "C:\\Windows\\System32\\cmd.exe";
    }
    const std::filesystem::path cmd_exe = resolve_executable_path(utf8_to_path(comspec_u8));
    if (cmd_exe.empty()) {
        return {};
    }

    // Use cmd.exe /u /d /s /c "\"<vcvars>\" >nul 2>nul && set" directly via CreateProcessW:
    //  - /d disables AutoRun registry commands.
    //  - /s strips strictly the outer quotes around the command string.
    //  - /u emits the internal `set` builtin output in pure UTF-16LE (zero ACP/OEM loss).
    const std::wstring cmd_w = cmd_exe.wstring();
    std::wstring cmdline_w = quote_win32_arg_wide(cmd_w) +
                             L" /u /d /s /c \"call \"" + vcvars_w + L"\" >nul 2>nul && set\"";
    std::vector<wchar_t> cmdline_buf(cmdline_w.begin(), cmdline_w.end());
    cmdline_buf.push_back(L'\0');

    SECURITY_ATTRIBUTES sa{};
    sa.nLength = sizeof(sa);
    sa.bInheritHandle = TRUE;

    HANDLE out_read = nullptr;
    HANDLE out_write = nullptr;
    if (!::CreatePipe(&out_read, &out_write, &sa, 0) ||
        !::SetHandleInformation(out_read, HANDLE_FLAG_INHERIT, 0)) {
        if (out_read) ::CloseHandle(out_read);
        if (out_write) ::CloseHandle(out_write);
        return {};
    }

    HANDLE nul_h = ::CreateFileW(
        L"NUL", GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, &sa, OPEN_EXISTING, 0, nullptr);

    STARTUPINFOW si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdInput = (nul_h != INVALID_HANDLE_VALUE) ? nul_h : nullptr;
    si.hStdOutput = out_write;
    si.hStdError = (nul_h != INVALID_HANDLE_VALUE) ? nul_h : nullptr;

    PROCESS_INFORMATION pi{};
    const BOOL ok = ::CreateProcessW(
        cmd_w.c_str(),
        cmdline_buf.data(),
        nullptr,
        nullptr,
        TRUE,
        CREATE_UNICODE_ENVIRONMENT,
        nullptr,
        nullptr,
        &si,
        &pi);

    ::CloseHandle(out_write);
    if (nul_h != nullptr && nul_h != INVALID_HANDLE_VALUE) {
        ::CloseHandle(nul_h);
    }

    if (!ok) {
        ::CloseHandle(out_read);
        return {};
    }

    std::string raw_bytes;
    char buf[4096];
    for (;;) {
        DWORD n = 0;
        if (!::ReadFile(out_read, buf, sizeof(buf), &n, nullptr) || n == 0) {
            break;
        }
        raw_bytes.append(buf, n);
    }
    ::CloseHandle(out_read);

    ::WaitForSingleObject(pi.hProcess, INFINITE);
    DWORD exit_code = 1;
    ::GetExitCodeProcess(pi.hProcess, &exit_code);
    ::CloseHandle(pi.hThread);
    ::CloseHandle(pi.hProcess);

    if (exit_code != 0 || raw_bytes.empty()) {
        return {};
    }

    std::string utf8_env;
    if (raw_bytes.size() >= 2 && (raw_bytes.size() % 2 == 0) && raw_bytes.find('\0') != std::string::npos) {
        const auto* wptr = reinterpret_cast<const wchar_t*>(raw_bytes.data());
        const int wcount = static_cast<int>(raw_bytes.size() / sizeof(wchar_t));
        const int u8_len = ::WideCharToMultiByte(CP_UTF8, 0, wptr, wcount, nullptr, 0, nullptr, nullptr);
        if (u8_len > 0) {
            utf8_env.resize(static_cast<std::size_t>(u8_len));
            ::WideCharToMultiByte(CP_UTF8, 0, wptr, wcount, utf8_env.data(), u8_len, nullptr, nullptr);
        }
    } else {
        utf8_env = normalize_to_valid_utf8(raw_bytes);
    }

    return parse_env_lines(utf8_env);
}

const std::vector<std::pair<std::string, std::string>>& get_cached_vcvars64_env() {
    static std::mutex mtx;
    static bool attempted = false;
    static std::vector<std::pair<std::string, std::string>> cached;
    std::lock_guard<std::mutex> lock(mtx);
    if (!attempted) {
        cached = capture_vcvars64_env_uncached();
        attempted = true;
    }
    return cached;
}

#endif // _WIN32

} // namespace

CompilerKind classify_compiler_kind(const std::filesystem::path& compiler_path) noexcept {
    const std::string stem = to_ascii_lower(path_to_utf8(compiler_path.stem()));
    if (stem == "clang-cl" || stem.starts_with("clang-cl-")) {
        return CompilerKind::ClangCl;
    }
    if (stem == "cl") {
        return CompilerKind::Msvc;
    }
    return CompilerKind::GccLike;
}

std::vector<std::pair<std::string, std::string>> parse_env_lines(std::string_view text) {
    std::vector<std::pair<std::string, std::string>> env;
    std::size_t pos = 0;
    while (pos < text.size()) {
        const std::size_t nl = text.find('\n', pos);
        std::string_view line =
            (nl == std::string_view::npos) ? text.substr(pos) : text.substr(pos, nl - pos);
        if (!line.empty() && line.back() == '\r') {
            line.remove_suffix(1);
        }
        // Skip blank lines and Windows hidden per-drive variables starting with '=' (e.g. "=C:=C:\...")
        if (!line.empty() && line.front() != '=') {
            const std::size_t eq = line.find('=');
            if (eq != std::string_view::npos && eq > 0) {
                env.emplace_back(std::string(line.substr(0, eq)), std::string(line.substr(eq + 1)));
            }
        }
        if (nl == std::string_view::npos) {
            break;
        }
        pos = nl + 1;
    }
    return env;
}

std::string scrub_cpp_compiler_output(std::string_view raw_output,
                                      const std::filesystem::path& cpp_file,
                                      const std::filesystem::path& temp_dir,
                                      const std::filesystem::path& include_root,
                                      std::size_t max_bytes) {
    std::string cleaned = normalize_to_valid_utf8(raw_output);
    replace_all_string(cleaned, "\r\n", "\n", /*case_insensitive=*/false);
    replace_all_string(cleaned, "\r", "\n", /*case_insensitive=*/false);

#ifdef _WIN32
    constexpr bool kCaseInsensitivePaths = true;
#else
    constexpr bool kCaseInsensitivePaths = false;
#endif

    const std::string cpp_filename = path_to_utf8(cpp_file.filename());
    for (const auto& v : path_spelling_variants(cpp_file, /*with_trailing_sep=*/false)) {
        replace_all_string(cleaned, v, "<generated.cpp>", kCaseInsensitivePaths);
    }
    for (const auto& v : path_spelling_variants(temp_dir, /*with_trailing_sep=*/true)) {
        replace_all_string(cleaned, v, "", kCaseInsensitivePaths);
    }
    for (const auto& v : path_spelling_variants(temp_dir, /*with_trailing_sep=*/false)) {
        replace_all_string(cleaned, v, "<temp>", kCaseInsensitivePaths);
    }
    for (const auto& v : path_spelling_variants(include_root, /*with_trailing_sep=*/true)) {
        replace_all_string(cleaned, v, "", kCaseInsensitivePaths);
    }
    for (const auto& v : path_spelling_variants(include_root, /*with_trailing_sep=*/false)) {
        replace_all_string(cleaned, v, ".", kCaseInsensitivePaths);
    }
    if (!cpp_filename.empty()) {
        // Also normalize bare temp filename references if cl.exe printed just "module.cpp(12,5)"
        replace_all_string(cleaned, cpp_filename, "<generated.cpp>", kCaseInsensitivePaths);
    }

    // Strip leading/trailing whitespace and cl.exe's echoed "<generated.cpp>" banner line.
    std::string filtered;
    filtered.reserve(cleaned.size());
    std::size_t pos = 0;
    while (pos <= cleaned.size()) {
        const std::size_t nl = cleaned.find('\n', pos);
        std::string_view line =
            (nl == std::string::npos) ? std::string_view(cleaned).substr(pos)
                                      : std::string_view(cleaned).substr(pos, nl - pos);
        std::string_view trimmed = line;
        while (!trimmed.empty() && (trimmed.front() == ' ' || trimmed.front() == '\t')) {
            trimmed.remove_prefix(1);
        }
        while (!trimmed.empty() && (trimmed.back() == ' ' || trimmed.back() == '\t')) {
            trimmed.remove_suffix(1);
        }

        if (!trimmed.empty() && trimmed != "<generated.cpp>" && trimmed != cpp_filename) {
            if (!filtered.empty()) {
                filtered.push_back('\n');
            }
            filtered.append(line);
        }
        if (nl == std::string::npos) {
            break;
        }
        pos = nl + 1;
    }

    if (max_bytes == 0 || filtered.size() <= max_bytes) {
        return filtered;
    }

    std::size_t cut = 0;
    while (cut < filtered.size()) {
        const std::size_t step = valid_utf8_len(filtered, cut);
        const std::size_t adv = step > 0 ? step : 1;
        if (cut + adv > max_bytes) {
            break;
        }
        cut += adv;
    }
    std::string truncated = filtered.substr(0, cut);
    truncated += "...";
    return truncated;
}

std::optional<CppToolchain> discover_cpp_toolchain(std::string_view cxx_override,
                                                   std::string& err_out) {
    err_out.clear();

    auto resolve_explicit = [&](std::string_view raw_spec, std::string_view source_label)
        -> std::optional<CppToolchain> {
        const std::filesystem::path req_path = utf8_to_path(raw_spec);
        std::filesystem::path resolved = resolve_executable_path(req_path);
        std::vector<std::pair<std::string, std::string>> env;

#ifdef _WIN32
        if (resolved.empty()) {
            const auto& vc_env = get_cached_vcvars64_env();
            if (!vc_env.empty()) {
                resolved = resolve_executable_path(req_path, vc_env);
                if (!resolved.empty()) {
                    env = vc_env;
                }
            }
        }
#endif
        if (resolved.empty()) {
            err_out = "C++20 compiler specified via " + std::string(source_label) +
                      " was not found: '" + std::string(raw_spec) + "'";
            return std::nullopt;
        }

        const CompilerKind kind = classify_compiler_kind(resolved);
#ifdef _WIN32
        if ((kind == CompilerKind::Msvc || kind == CompilerKind::ClangCl) && env.empty()) {
            if (get_host_env_utf8("INCLUDE").empty() || get_host_env_utf8("LIB").empty()) {
                const auto& vc_env = get_cached_vcvars64_env();
                if (!vc_env.empty()) {
                    env = vc_env;
                }
            }
        }
#endif
        return CppToolchain{kind, std::move(resolved), std::move(env)};
    };

    if (!cxx_override.empty()) {
        return resolve_explicit(cxx_override, "'--cxx'");
    }

    const std::string env_cxx = get_host_env_utf8("CAI_CXX");
    if (!env_cxx.empty()) {
        return resolve_explicit(env_cxx, "environment variable 'CAI_CXX'");
    }

#ifdef _WIN32
    // 1. Active Developer Command Prompt / Developer PowerShell fast path (0 ms)
    if (!get_host_env_utf8("INCLUDE").empty() && !get_host_env_utf8("LIB").empty()) {
        const std::filesystem::path cl_fast = resolve_executable_path(utf8_to_path("cl.exe"));
        if (!cl_fast.empty()) {
            return CppToolchain{CompilerKind::Msvc, cl_fast, {}};
        }
    }

    // 2. Visual Studio installation via vswhere.exe + vcvars64.bat
    const auto& vc_env = get_cached_vcvars64_env();
    if (!vc_env.empty()) {
        const std::filesystem::path cl_vc = resolve_executable_path(utf8_to_path("cl.exe"), vc_env);
        if (!cl_vc.empty()) {
            return CppToolchain{CompilerKind::Msvc, cl_vc, vc_env};
        }
    }

    // 3. Fallback compilers on PATH
    for (const char* cand : {"clang++", "g++", "clang-cl"}) {
        const std::filesystem::path found = resolve_executable_path(utf8_to_path(cand));
        if (!found.empty()) {
            const CompilerKind kind = classify_compiler_kind(found);
            return CppToolchain{kind, found, (kind == CompilerKind::ClangCl) ? vc_env : std::vector<std::pair<std::string, std::string>>{}};
        }
    }

    err_out = "no C++20 compiler found (searched MSVC cl.exe via vswhere/vcvars64, clang++, g++, clang-cl); "
              "install a C++20 compiler or pass '--cxx <compiler>'";
    return std::nullopt;
#else
    for (const char* cand : {"clang++", "g++", "c++"}) {
        const std::filesystem::path found = resolve_executable_path(utf8_to_path(cand));
        if (!found.empty()) {
            return CppToolchain{classify_compiler_kind(found), found, {}};
        }
    }
    err_out = "no C++20 compiler found on PATH (searched clang++, g++, c++); "
              "install a C++20 compiler or pass '--cxx <compiler>'";
    return std::nullopt;
#endif
}

CppCompileResult compile_cpp_tu(const CppToolchain& toolchain,
                                const std::filesystem::path& cpp_file,
                                const std::filesystem::path& temp_dir,
                                const std::filesystem::path& output_exe,
                                const std::filesystem::path& include_root,
                                BuildProfile profile) {
    ProcessSpec spec;
    spec.executable = toolchain.compiler;
    spec.cwd = temp_dir;
    spec.env = toolchain.env;
    spec.inherit_stdio = false;

    if (toolchain.kind == CompilerKind::Msvc || toolchain.kind == CompilerKind::ClangCl) {
        const std::filesystem::path temp_obj = temp_dir / utf8_to_path("module.obj");
        spec.args.push_back("/nologo");
        spec.args.push_back("/utf-8");
        if (toolchain.kind == CompilerKind::Msvc) {
            // /diagnostics:caret is MSVC-only; omit for clang-cl.
            spec.args.push_back("/diagnostics:caret");
        }
        spec.args.push_back("/std:c++20");
        spec.args.push_back("/EHsc");
        spec.args.push_back("/W4");
        spec.args.push_back("/permissive-");
        if (!include_root.empty()) {
            spec.args.push_back("/I" + path_to_utf8(include_root));
        }
        if (profile == BuildProfile::Release) {
            spec.args.push_back("/O2");
            spec.args.push_back("/DNDEBUG");
        } else {
            spec.args.push_back("/Od");
            if (profile == BuildProfile::BuildDebug) {
                spec.args.push_back("/Z7");
            }
        }
        spec.args.push_back(path_to_utf8(cpp_file));
        spec.args.push_back("/Fo:" + path_to_utf8(temp_obj));
        spec.args.push_back("/Fe:" + path_to_utf8(output_exe));
        spec.args.push_back("/link");
        spec.args.push_back("/INCREMENTAL:NO");
    } else {
        spec.args.push_back("-std=c++20");
        spec.args.push_back("-Wall");
        spec.args.push_back("-Wextra");
        spec.args.push_back("-Wpedantic");
        if (!include_root.empty()) {
            spec.args.push_back("-I" + path_to_utf8(include_root));
        }
        if (profile == BuildProfile::Release) {
            spec.args.push_back("-O2");
            spec.args.push_back("-DNDEBUG");
        } else {
            spec.args.push_back("-O0");
            if (profile == BuildProfile::BuildDebug) {
                spec.args.push_back("-g");
            }
        }
        spec.args.push_back(path_to_utf8(cpp_file));
        spec.args.push_back("-o");
        spec.args.push_back(path_to_utf8(output_exe));
    }

    const ProcessResult proc = run_process(spec);
    if (!proc.launched) {
        return CppCompileResult{false, "failed to launch C++20 compiler: " + proc.launch_error};
    }

    std::string combined = proc.stdout_text;
    if (!proc.stderr_text.empty()) {
        if (!combined.empty() && combined.back() != '\n') {
            combined.push_back('\n');
        }
        combined += proc.stderr_text;
    }

    if (proc.exit_code == 0) {
        return CppCompileResult{true, {}};
    }

    std::string scrubbed =
        scrub_cpp_compiler_output(combined, cpp_file, temp_dir, include_root, /*max_bytes=*/600);
    if (scrubbed.empty()) {
        scrubbed = "C++20 compiler exited with code " + std::to_string(proc.exit_code);
    }
    return CppCompileResult{false, std::move(scrubbed)};
}

} // namespace cai
