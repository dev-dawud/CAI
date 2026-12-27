#include "proc_runner.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <system_error>
#include <thread>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <cwchar>
#include <windows.h>
#else
#include <cerrno>
#include <fcntl.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

namespace cai {

std::string path_to_utf8(const std::filesystem::path& p) {
    const std::u8string u8 = p.u8string();
    return std::string(reinterpret_cast<const char*>(u8.data()), u8.size());
}

std::filesystem::path utf8_to_path(std::string_view utf8) {
    const std::u8string u8(reinterpret_cast<const char8_t*>(utf8.data()), utf8.size());
    return std::filesystem::path(u8);
}

std::wstring quote_win32_arg_wide(std::wstring_view arg) {
    if (!arg.empty()) {
        bool needs_quotes = false;
        for (wchar_t ch : arg) {
            if (ch == L' ' || ch == L'\t' || ch == L'\n' || ch == L'\v' || ch == L'"') {
                needs_quotes = true;
                break;
            }
        }
        if (!needs_quotes) {
            return std::wstring(arg);
        }
    }

    std::wstring out;
    out.reserve(arg.size() + 4);
    out.push_back(L'"');
    for (auto it = arg.begin();; ++it) {
        std::size_t num_backslashes = 0;
        while (it != arg.end() && *it == L'\\') {
            ++it;
            ++num_backslashes;
        }
        if (it == arg.end()) {
            out.append(num_backslashes * 2, L'\\');
            break;
        }
        if (*it == L'"') {
            out.append(num_backslashes * 2 + 1, L'\\');
            out.push_back(L'"');
        } else {
            out.append(num_backslashes, L'\\');
            out.push_back(*it);
        }
    }
    out.push_back(L'"');
    return out;
}

namespace {

#ifdef _WIN32

std::wstring utf8_to_wide(std::string_view s) {
    if (s.empty()) {
        return {};
    }
    const int needed = ::MultiByteToWideChar(
        CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    if (needed <= 0) {
        return {};
    }
    std::wstring out(static_cast<std::size_t>(needed), L'\0');
    ::MultiByteToWideChar(
        CP_UTF8, 0, s.data(), static_cast<int>(s.size()), out.data(), needed);
    return out;
}

std::string wide_to_utf8(std::wstring_view w) {
    if (w.empty()) {
        return {};
    }
    const int needed = ::WideCharToMultiByte(
        CP_UTF8, 0, w.data(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
    if (needed <= 0) {
        return {};
    }
    std::string out(static_cast<std::size_t>(needed), '\0');
    ::WideCharToMultiByte(
        CP_UTF8, 0, w.data(), static_cast<int>(w.size()), out.data(), needed, nullptr, nullptr);
    return out;
}

std::string format_win32_error(DWORD err_code) {
    wchar_t* msg_buf = nullptr;
    const DWORD len = ::FormatMessageW(
        FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS,
        nullptr,
        err_code,
        MAKELANGID(LANG_ENGLISH, SUBLANG_ENGLISH_US),
        reinterpret_cast<LPWSTR>(&msg_buf),
        0,
        nullptr);
    std::string result = "Win32 error " + std::to_string(err_code);
    if (len > 0 && msg_buf != nullptr) {
        std::wstring wmsg(msg_buf, len);
        while (!wmsg.empty() && (wmsg.back() == L'\r' || wmsg.back() == L'\n' || wmsg.back() == L' ')) {
            wmsg.pop_back();
        }
        if (!wmsg.empty()) {
            result += " (" + wide_to_utf8(wmsg) + ")";
        }
    }
    if (msg_buf != nullptr) {
        ::LocalFree(msg_buf);
    }
    return result;
}

std::wstring get_win_env_var(std::wstring_view name) {
    std::wstring key(name);
    const DWORD needed = ::GetEnvironmentVariableW(key.c_str(), nullptr, 0);
    if (needed == 0) {
        return {};
    }
    std::wstring val(needed - 1, L'\0');
    const DWORD written = ::GetEnvironmentVariableW(key.c_str(), val.data(), needed);
    if (written == 0) {
        return {};
    }
    val.resize(written);
    return val;
}

bool ascii_iequals(std::string_view a, std::string_view b) noexcept {
    if (a.size() != b.size()) {
        return false;
    }
    for (std::size_t i = 0; i < a.size(); ++i) {
        char ca = a[i];
        char cb = b[i];
        if (ca >= 'A' && ca <= 'Z') ca = static_cast<char>(ca - 'A' + 'a');
        if (cb >= 'A' && cb <= 'Z') cb = static_cast<char>(cb - 'A' + 'a');
        if (ca != cb) {
            return false;
        }
    }
    return true;
}

std::wstring lookup_env_wide(const std::vector<std::pair<std::string, std::string>>& env_override,
                             std::string_view key_utf8,
                             std::wstring_view key_wide) {
    for (auto it = env_override.rbegin(); it != env_override.rend(); ++it) {
        if (ascii_iequals(it->first, key_utf8)) {
            return utf8_to_wide(it->second);
        }
    }
    if (!env_override.empty()) {
        return {};
    }
    return get_win_env_var(key_wide);
}

std::vector<std::wstring> split_semicolon_list(std::wstring_view list, bool strip_quotes) {
    std::vector<std::wstring> items;
    std::size_t pos = 0;
    while (pos <= list.size()) {
        const std::size_t sep = list.find(L';', pos);
        std::wstring_view item =
            (sep == std::wstring_view::npos) ? list.substr(pos) : list.substr(pos, sep - pos);
        std::wstring cleaned;
        cleaned.reserve(item.size());
        for (wchar_t ch : item) {
            if (!strip_quotes || ch != L'"') {
                cleaned.push_back(ch);
            }
        }
        if (!cleaned.empty()) {
            items.push_back(std::move(cleaned));
        }
        if (sep == std::wstring_view::npos) {
            break;
        }
        pos = sep + 1;
    }
    return items;
}

std::vector<std::wstring> candidate_win_extensions(
    const std::vector<std::pair<std::string, std::string>>& env_override) {
    std::wstring pathext = lookup_env_wide(env_override, "PATHEXT", L"PATHEXT");
    if (pathext.empty()) {
        pathext = L".EXE;.COM;.BAT;.CMD";
    }
    auto exts = split_semicolon_list(pathext, /*strip_quotes=*/true);
    // Prefer .EXE first so native PE binaries win cleanly over batch shims when both exist.
    std::stable_sort(exts.begin(), exts.end(), [](const std::wstring& a, const std::wstring& b) {
        const bool a_exe = (_wcsicmp(a.c_str(), L".exe") == 0);
        const bool b_exe = (_wcsicmp(b.c_str(), L".exe") == 0);
        return a_exe && !b_exe;
    });
    return exts;
}

std::wstring search_path_win32(const wchar_t* search_dirs,
                               const wchar_t* name,
                               const wchar_t* ext) {
    DWORD needed = ::SearchPathW(search_dirs, name, ext, 0, nullptr, nullptr);
    if (needed == 0) {
        return {};
    }
    std::wstring buf(needed, L'\0');
    DWORD written = ::SearchPathW(search_dirs, name, ext, needed, buf.data(), nullptr);
    if (written == 0 || written >= needed) {
        return {};
    }
    buf.resize(written);
    std::error_code ec;
    const std::filesystem::path p(buf);
    if (std::filesystem::is_regular_file(p, ec)) {
        return buf;
    }
    return {};
}

std::vector<wchar_t> build_sorted_unicode_env_block(
    const std::vector<std::pair<std::string, std::string>>& env) {
    std::vector<std::pair<std::wstring, std::wstring>> wide_pairs;
    wide_pairs.reserve(env.size());
    for (const auto& kv : env) {
        if (kv.first.empty() || kv.first[0] == '=' ||
            kv.first.find('=') != std::string::npos ||
            kv.first.find('\0') != std::string::npos ||
            kv.second.find('\0') != std::string::npos) {
            continue;
        }
        std::wstring wk = utf8_to_wide(kv.first);
        if (wk.empty()) {
            continue;
        }
        std::wstring wv = utf8_to_wide(kv.second);
        // Case-insensitive deduplication (last entry wins)
        bool updated = false;
        for (auto& existing : wide_pairs) {
            if (_wcsicmp(existing.first.c_str(), wk.c_str()) == 0) {
                existing.first = std::move(wk);
                existing.second = std::move(wv);
                updated = true;
                break;
            }
        }
        if (!updated) {
            wide_pairs.emplace_back(std::move(wk), std::move(wv));
        }
    }

    // CreateProcessW requires CREATE_UNICODE_ENVIRONMENT blocks to be sorted case-insensitively.
    std::sort(wide_pairs.begin(), wide_pairs.end(),
              [](const auto& a, const auto& b) {
                  return _wcsicmp(a.first.c_str(), b.first.c_str()) < 0;
              });

    std::vector<wchar_t> block;
    std::size_t total_chars = 2;
    for (const auto& kv : wide_pairs) {
        total_chars += kv.first.size() + 1 + kv.second.size() + 1;
    }
    block.reserve(total_chars);
    for (const auto& kv : wide_pairs) {
        block.insert(block.end(), kv.first.begin(), kv.first.end());
        block.push_back(L'=');
        block.insert(block.end(), kv.second.begin(), kv.second.end());
        block.push_back(L'\0');
    }
    if (block.empty()) {
        block.push_back(L'\0');
    }
    block.push_back(L'\0');
    return block;
}

void suppress_windows_error_dialogs_once() noexcept {
    static std::atomic<bool> initialized{false};
    if (!initialized.exchange(true)) {
        ::SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX | SEM_NOOPENFILEERRORBOX);
    }
}

#else // POSIX

std::string lookup_env_posix(const std::vector<std::pair<std::string, std::string>>& env_override,
                             std::string_view key) {
    for (auto it = env_override.rbegin(); it != env_override.rend(); ++it) {
        if (it->first == key) {
            return it->second;
        }
    }
    if (!env_override.empty()) {
        return {};
    }
    const std::string key_s(key);
    if (const char* val = std::getenv(key_s.c_str())) {
        return std::string(val);
    }
    return {};
}

#endif

std::uint64_t current_process_id() noexcept {
#ifdef _WIN32
    return static_cast<std::uint64_t>(::GetCurrentProcessId());
#else
    return static_cast<std::uint64_t>(::getpid());
#endif
}

} // namespace

std::filesystem::path resolve_executable_path(
    const std::filesystem::path& exe,
    const std::vector<std::pair<std::string, std::string>>& env_override) {
    if (exe.empty()) {
        return {};
    }

    std::error_code ec;
#ifdef _WIN32
    const std::wstring exe_w = exe.wstring();
    const bool has_sep = (exe_w.find(L'\\') != std::wstring::npos) ||
                         (exe_w.find(L'/') != std::wstring::npos) ||
                         exe.has_root_name();
    const auto exts = candidate_win_extensions(env_override);

    if (has_sep) {
        const std::filesystem::path abs_p = std::filesystem::absolute(exe, ec);
        if (!ec && std::filesystem::is_regular_file(abs_p, ec)) {
            return abs_p;
        }
        if (!exe.has_extension()) {
            for (const auto& ext : exts) {
                std::filesystem::path with_ext = abs_p;
                with_ext += ext;
                if (std::filesystem::is_regular_file(with_ext, ec)) {
                    return with_ext;
                }
            }
        }
        return {};
    }

    std::wstring path_env = lookup_env_wide(env_override, "PATH", L"PATH");
    if (path_env.empty()) {
        return {};
    }

    if (exe.has_extension()) {
        std::wstring found = search_path_win32(path_env.c_str(), exe_w.c_str(), nullptr);
        if (!found.empty()) {
            return std::filesystem::path(found);
        }
    }
    for (const auto& ext : exts) {
        std::wstring found = search_path_win32(path_env.c_str(), exe_w.c_str(), ext.c_str());
        if (!found.empty()) {
            return std::filesystem::path(found);
        }
    }
    return {};
#else
    const std::string exe_u8 = path_to_utf8(exe);
    if (exe_u8.find('/') != std::string::npos) {
        const std::filesystem::path abs_p = std::filesystem::absolute(exe, ec);
        if (!ec && std::filesystem::is_regular_file(abs_p, ec) &&
            ::access(abs_p.c_str(), X_OK) == 0) {
            return abs_p;
        }
        return {};
    }

    const std::string path_env = lookup_env_posix(env_override, "PATH");
    std::size_t pos = 0;
    while (pos <= path_env.size()) {
        const std::size_t sep = path_env.find(':', pos);
        const std::string_view dir_sv =
            (sep == std::string::npos) ? std::string_view(path_env).substr(pos)
                                       : std::string_view(path_env).substr(pos, sep - pos);
        if (!dir_sv.empty()) {
            const std::filesystem::path cand = utf8_to_path(dir_sv) / exe;
            if (std::filesystem::is_regular_file(cand, ec) &&
                ::access(cand.c_str(), X_OK) == 0) {
                const std::filesystem::path abs_p = std::filesystem::absolute(cand, ec);
                return ec ? cand : abs_p;
            }
        }
        if (sep == std::string::npos) {
            break;
        }
        pos = sep + 1;
    }
    return {};
#endif
}

ProcessResult run_process(const ProcessSpec& spec) {
    ProcessResult res;
    const std::filesystem::path resolved_exe = resolve_executable_path(spec.executable, spec.env);
    if (resolved_exe.empty()) {
        res.launch_error = "executable not found: '" + path_to_utf8(spec.executable) + "'";
        return res;
    }

#ifdef _WIN32
    suppress_windows_error_dialogs_once();

    const std::wstring exe_w = resolved_exe.wstring();
    std::wstring cmdline_w = quote_win32_arg_wide(exe_w);
    for (const auto& arg : spec.args) {
        cmdline_w.push_back(L' ');
        cmdline_w += quote_win32_arg_wide(utf8_to_wide(arg));
    }
    // CreateProcessW requires a mutable NUL-terminated buffer for lpCommandLine.
    std::vector<wchar_t> cmdline_buf(cmdline_w.begin(), cmdline_w.end());
    cmdline_buf.push_back(L'\0');

    std::wstring cwd_w;
    const wchar_t* cwd_ptr = nullptr;
    if (!spec.cwd.empty()) {
        cwd_w = spec.cwd.wstring();
        cwd_ptr = cwd_w.c_str();
    }

    std::vector<wchar_t> env_block;
    void* env_ptr = nullptr;
    if (!spec.env.empty()) {
        env_block = build_sorted_unicode_env_block(spec.env);
        env_ptr = env_block.data();
    }

    STARTUPINFOW si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};

    HANDLE out_read = nullptr;
    HANDLE out_write = nullptr;
    HANDLE err_read = nullptr;
    HANDLE err_write = nullptr;
    HANDLE nul_in = nullptr;

    auto close_handle_if = [](HANDLE& h) noexcept {
        if (h != nullptr && h != INVALID_HANDLE_VALUE) {
            ::CloseHandle(h);
            h = nullptr;
        }
    };

    if (!spec.inherit_stdio) {
        SECURITY_ATTRIBUTES sa{};
        sa.nLength = sizeof(sa);
        sa.lpSecurityDescriptor = nullptr;
        sa.bInheritHandle = TRUE;

        if (!::CreatePipe(&out_read, &out_write, &sa, 0) ||
            !::SetHandleInformation(out_read, HANDLE_FLAG_INHERIT, 0) ||
            !::CreatePipe(&err_read, &err_write, &sa, 0) ||
            !::SetHandleInformation(err_read, HANDLE_FLAG_INHERIT, 0)) {
            const DWORD err = ::GetLastError();
            close_handle_if(out_read);
            close_handle_if(out_write);
            close_handle_if(err_read);
            close_handle_if(err_write);
            res.launch_error = "failed to create stdio pipes: " + format_win32_error(err);
            return res;
        }

        nul_in = ::CreateFileW(
            L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, &sa, OPEN_EXISTING, 0, nullptr);

        si.dwFlags = STARTF_USESTDHANDLES;
        si.hStdInput = (nul_in != INVALID_HANDLE_VALUE) ? nul_in : nullptr;
        si.hStdOutput = out_write;
        si.hStdError = err_write;
    }

    const BOOL ok = ::CreateProcessW(
        exe_w.c_str(),
        cmdline_buf.data(),
        nullptr,
        nullptr,
        TRUE,
        CREATE_UNICODE_ENVIRONMENT,
        env_ptr,
        cwd_ptr,
        &si,
        &pi);

    // Parent must close child-side pipe handles immediately so ReadFile reaches EOF on child exit.
    close_handle_if(out_write);
    close_handle_if(err_write);
    close_handle_if(nul_in);

    if (!ok) {
        const DWORD err = ::GetLastError();
        close_handle_if(out_read);
        close_handle_if(err_read);
        res.launch_error = "CreateProcessW failed for '" + path_to_utf8(resolved_exe) +
                           "': " + format_win32_error(err);
        return res;
    }

    res.launched = true;

    if (!spec.inherit_stdio) {
        auto drain_pipe = [](HANDLE pipe_h, std::string& dst) {
            char buf[4096];
            for (;;) {
                DWORD bytes_read = 0;
                const BOOL r = ::ReadFile(pipe_h, buf, sizeof(buf), &bytes_read, nullptr);
                if (!r || bytes_read == 0) {
                    break;
                }
                dst.append(buf, bytes_read);
            }
        };

        std::thread out_thread(drain_pipe, out_read, std::ref(res.stdout_text));
        std::thread err_thread(drain_pipe, err_read, std::ref(res.stderr_text));
        out_thread.join();
        err_thread.join();

        close_handle_if(out_read);
        close_handle_if(err_read);
    }

    ::WaitForSingleObject(pi.hProcess, INFINITE);
    DWORD exit_dword = 1;
    if (::GetExitCodeProcess(pi.hProcess, &exit_dword)) {
        res.exit_code = static_cast<int>(exit_dword);
    }
    ::CloseHandle(pi.hThread);
    ::CloseHandle(pi.hProcess);
    return res;

#else // POSIX
    int out_pipe[2] = {-1, -1};
    int err_pipe[2] = {-1, -1};
    int status_pipe[2] = {-1, -1};

    auto close_fd_if = [](int& fd) noexcept {
        if (fd >= 0) {
            ::close(fd);
            fd = -1;
        }
    };

    if (::pipe(status_pipe) != 0 ||
        ::fcntl(status_pipe[0], F_SETFD, FD_CLOEXEC) != 0 ||
        ::fcntl(status_pipe[1], F_SETFD, FD_CLOEXEC) != 0) {
        const int err = errno;
        close_fd_if(status_pipe[0]);
        close_fd_if(status_pipe[1]);
        res.launch_error = std::string("pipe/fcntl failed: ") + std::strerror(err);
        return res;
    }

    if (!spec.inherit_stdio) {
        if (::pipe(out_pipe) != 0 || ::pipe(err_pipe) != 0 ||
            ::fcntl(out_pipe[0], F_SETFD, FD_CLOEXEC) != 0 ||
            ::fcntl(err_pipe[0], F_SETFD, FD_CLOEXEC) != 0) {
            const int err = errno;
            close_fd_if(out_pipe[0]);
            close_fd_if(out_pipe[1]);
            close_fd_if(err_pipe[0]);
            close_fd_if(err_pipe[1]);
            close_fd_if(status_pipe[0]);
            close_fd_if(status_pipe[1]);
            res.launch_error = std::string("stdio pipe failed: ") + std::strerror(err);
            return res;
        }
    }

    const std::string exe_s = resolved_exe.string();
    std::vector<std::string> argv_storage;
    argv_storage.reserve(spec.args.size() + 1);
    argv_storage.push_back(exe_s);
    for (const auto& a : spec.args) {
        argv_storage.push_back(a);
    }
    std::vector<char*> argv_ptrs;
    argv_ptrs.reserve(argv_storage.size() + 1);
    for (auto& s : argv_storage) {
        argv_ptrs.push_back(s.data());
    }
    argv_ptrs.push_back(nullptr);

    std::vector<std::string> env_storage;
    std::vector<char*> env_ptrs;
    if (!spec.env.empty()) {
        env_storage.reserve(spec.env.size());
        for (const auto& kv : spec.env) {
            if (!kv.first.empty() && kv.first.find('=') == std::string::npos) {
                env_storage.push_back(kv.first + "=" + kv.second);
            }
        }
        env_ptrs.reserve(env_storage.size() + 1);
        for (auto& s : env_storage) {
            env_ptrs.push_back(s.data());
        }
        env_ptrs.push_back(nullptr);
    }

    const pid_t pid = ::fork();
    if (pid < 0) {
        const int err = errno;
        close_fd_if(out_pipe[0]);
        close_fd_if(out_pipe[1]);
        close_fd_if(err_pipe[0]);
        close_fd_if(err_pipe[1]);
        close_fd_if(status_pipe[0]);
        close_fd_if(status_pipe[1]);
        res.launch_error = std::string("fork failed: ") + std::strerror(err);
        return res;
    }

    if (pid == 0) {
        close_fd_if(status_pipe[0]);
        if (!spec.inherit_stdio) {
            close_fd_if(out_pipe[0]);
            close_fd_if(err_pipe[0]);
            const int dev_null = ::open("/dev/null", O_RDONLY);
            if (dev_null >= 0) {
                (void)::dup2(dev_null, STDIN_FILENO);
                ::close(dev_null);
            }
            (void)::dup2(out_pipe[1], STDOUT_FILENO);
            (void)::dup2(err_pipe[1], STDERR_FILENO);
            close_fd_if(out_pipe[1]);
            close_fd_if(err_pipe[1]);
        }

        if (!spec.cwd.empty()) {
            if (::chdir(spec.cwd.c_str()) != 0) {
                const int err = errno;
                (void)::write(status_pipe[1], &err, sizeof(err));
                ::_exit(127);
            }
        }

        if (!spec.env.empty()) {
            ::execve(exe_s.c_str(), argv_ptrs.data(), env_ptrs.data());
        } else {
            ::execv(exe_s.c_str(), argv_ptrs.data());
        }
        const int err = errno;
        (void)::write(status_pipe[1], &err, sizeof(err));
        ::_exit(127);
    }

    close_fd_if(status_pipe[1]);
    if (!spec.inherit_stdio) {
        close_fd_if(out_pipe[1]);
        close_fd_if(err_pipe[1]);
    }

    int child_exec_errno = 0;
    const ssize_t status_bytes = ::read(status_pipe[0], &child_exec_errno, sizeof(child_exec_errno));
    close_fd_if(status_pipe[0]);

    if (!spec.inherit_stdio) {
        auto drain_fd = [](int fd, std::string& dst) {
            char buf[4096];
            for (;;) {
                const ssize_t n = ::read(fd, buf, sizeof(buf));
                if (n > 0) {
                    dst.append(buf, static_cast<std::size_t>(n));
                } else if (n == 0 || errno != EINTR) {
                    break;
                }
            }
        };
        std::thread out_thread(drain_fd, out_pipe[0], std::ref(res.stdout_text));
        std::thread err_thread(drain_fd, err_pipe[0], std::ref(res.stderr_text));
        out_thread.join();
        err_thread.join();
        close_fd_if(out_pipe[0]);
        close_fd_if(err_pipe[0]);
    }

    int wstatus = 0;
    while (::waitpid(pid, &wstatus, 0) < 0 && errno == EINTR) {
    }

    if (status_bytes > 0 && child_exec_errno != 0) {
        res.launched = false;
        res.launch_error = std::string("exec failed: ") + std::strerror(child_exec_errno);
        return res;
    }

    res.launched = true;
    if (WIFEXITED(wstatus)) {
        res.exit_code = WEXITSTATUS(wstatus);
    } else if (WIFSIGNALED(wstatus)) {
        res.exit_code = 128 + WTERMSIG(wstatus);
    } else {
        res.exit_code = 1;
    }
    return res;
#endif
}

ScopedTempDir::ScopedTempDir() {
    static std::atomic<std::uint64_t> seq{0};
    std::error_code ec;
    std::filesystem::path base = std::filesystem::temp_directory_path(ec);
    if (ec || base.empty()) {
        ec.clear();
        base = std::filesystem::current_path(ec);
    }
    if (ec || base.empty()) {
        error_ = "unable to resolve temporary directory";
        return;
    }

    const auto now_ns = static_cast<std::uint64_t>(
        std::chrono::steady_clock::now().time_since_epoch().count());
    const std::uint64_t id = seq.fetch_add(1, std::memory_order_relaxed);
    const std::string folder = "cai_" + std::to_string(current_process_id()) + "_" +
                               std::to_string(now_ns) + "_" + std::to_string(id);

    dir_ = base / utf8_to_path(folder);
    std::filesystem::create_directories(dir_, ec);
    if (ec) {
        error_ = "failed to create temporary directory '" + path_to_utf8(dir_) + "': " + ec.message();
        dir_.clear();
        return;
    }
    ok_ = true;
}

ScopedTempDir::~ScopedTempDir() noexcept {
    if (!ok_ || dir_.empty()) {
        return;
    }
    std::error_code ec;
    std::filesystem::remove_all(dir_, ec);
#ifdef _WIN32
    if (ec) {
        std::this_thread::sleep_for(std::chrono::milliseconds(15));
        ec.clear();
        std::filesystem::remove_all(dir_, ec);
    }
#endif
}

} // namespace cai
