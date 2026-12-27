#include "module_loader.h"

#include "lexer.h"
#include "parser.h"

#include <filesystem>
#include <fstream>
#include <sstream>
#include <unordered_map>
#include <unordered_set>
#include <utility>

namespace cai {

namespace {

namespace fs = std::filesystem;

struct DiagFileGuard {
    DiagBag& diags;
    std::string prev;

    DiagFileGuard(DiagBag& d, std::string file) : diags(d), prev(d.default_file()) {
        diags.set_default_file(std::move(file));
    }
    ~DiagFileGuard() {
        diags.set_default_file(std::move(prev));
    }

    DiagFileGuard(const DiagFileGuard&) = delete;
    DiagFileGuard& operator=(const DiagFileGuard&) = delete;
};

bool is_ident_char_local(char c) noexcept {
    return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
           (c >= '0' && c <= '9') || c == '_';
}

bool read_file_bytes(const fs::path& path, std::string& content) {
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        return false;
    }
    std::ostringstream ss;
    ss << in.rdbuf();
    content = ss.str();
    return static_cast<bool>(in) || in.eof();
}

std::string path_to_generic_utf8(const fs::path& p) {
    const std::u8string u8 = p.generic_u8string();
    return std::string(reinterpret_cast<const char*>(u8.data()), u8.size());
}

bool is_contained_in_dir(const fs::path& canon_target, const fs::path& canon_root) {
    if (canon_target.root_name() != canon_root.root_name() ||
        canon_target.root_directory() != canon_root.root_directory()) {
        return false;
    }
    const fs::path rel = canon_target.lexically_relative(canon_root);
    if (rel.empty() || rel.is_absolute()) {
        return false;
    }
    const auto first = *rel.begin();
    if (first == "..") {
        return false;
    }
    return true;
}

bool validate_import_path_syntax(std::string_view raw, std::string& hint_out) {
    if (raw.empty()) {
        hint_out = "import path must not be empty (e.g. 'import \"sub/util.cai\"')";
        return false;
    }
    if (raw.find('\0') != std::string_view::npos) {
        hint_out = "import path must not contain NUL bytes";
        return false;
    }
    if (raw.starts_with('<') || raw.ends_with('>')) {
        hint_out = "use 'extern \"<header>\" fn ...' for C++ system headers; 'import' loads relative '.cai' files";
        return false;
    }
    if (raw.find('\\') != std::string_view::npos) {
        hint_out = "use forward slashes '/' in import paths (e.g. 'import \"sub/util.cai\"')";
        return false;
    }
    if (raw.starts_with('/') || raw.find(':') != std::string_view::npos) {
        hint_out = "import path must be a relative path inside the project directory (no leading '/' or drive prefix)";
        return false;
    }
    if (raw.find("//") != std::string_view::npos) {
        hint_out = "remove empty '//' path segments in import path";
        return false;
    }

    // Validate every '/'-separated segment
    std::size_t pos = 0;
    while (pos <= raw.size()) {
        const std::size_t slash = raw.find('/', pos);
        const std::string_view seg =
            (slash == std::string_view::npos) ? raw.substr(pos) : raw.substr(pos, slash - pos);
        if (seg.empty() || seg == "." || seg == "..") {
            hint_out = "import path cannot contain '.', '..', or empty directory traversal segments";
            return false;
        }
        for (char c : seg) {
            if (!is_ident_char_local(c) && c != '.' && c != '+' && c != '-') {
                hint_out = "import path may contain only [A-Za-z0-9_./+-]";
                return false;
            }
        }
        if (slash == std::string_view::npos) {
            break;
        }
        pos = slash + 1;
    }

    if (raw.size() <= 4 || !raw.ends_with(".cai")) {
        if (raw.ends_with(".h") || raw.ends_with(".hpp") || raw.ends_with(".hh")) {
            hint_out = "use 'extern \"" + std::string(raw) +
                       "\" fn ...' for C++ headers; 'import' loads '.cai' files";
        } else {
            hint_out = "import path must end with '.cai' (e.g. 'import \"" + std::string(raw) + ".cai\"')";
        }
        return false;
    }
    return true;
}

std::string normalize_local_extern_header(std::string_view rel_dir, std::string_view header) {
    // Strip any redundant leading "./" segments while keeping validated relative segments clean
    std::string combined;
    if (!rel_dir.empty()) {
        combined.reserve(rel_dir.size() + 1 + header.size());
        combined.append(rel_dir);
        combined.push_back('/');
        combined.append(header);
    } else {
        combined.assign(header);
    }

    std::string normalized;
    std::size_t pos = 0;
    while (pos <= combined.size()) {
        const std::size_t slash = combined.find('/', pos);
        const std::string_view seg = (slash == std::string_view::npos)
                                         ? std::string_view(combined).substr(pos)
                                         : std::string_view(combined).substr(pos, slash - pos);
        if (seg != "." && !seg.empty()) {
            if (!normalized.empty()) {
                normalized.push_back('/');
            }
            normalized.append(seg);
        }
        if (slash == std::string_view::npos) {
            break;
        }
        pos = slash + 1;
    }
    return normalized.empty() ? std::string(header) : normalized;
}

} // namespace

bool is_valid_extern_header_path(std::string_view path) noexcept {
    if (path.starts_with('<') && path.ends_with('>')) {
        path.remove_prefix(1);
        path.remove_suffix(1);
    }
    if (path.empty() || path.starts_with('/') || path.find("..") != std::string_view::npos ||
        path.find("//") != std::string_view::npos) {
        return false;
    }
    for (char c : path) {
        if (!is_ident_char_local(c) && c != '.' && c != '/' && c != '+' && c != '-') {
            return false;
        }
    }
    return true;
}

ModuleLoader::ModuleLoader(DiagBag& diags) noexcept : diags_(diags) {}

bool ModuleLoader::load(const std::string& entry_file_path, std::vector<LoadedModule>& out_modules) {
    out_modules.clear();

    const std::u8string entry_u8(
        reinterpret_cast<const char8_t*>(entry_file_path.data()),
        entry_file_path.size());
    const fs::path entry_fs(entry_u8);
    std::error_code ec;
    const bool entry_exists = fs::exists(entry_fs, ec);
    if (ec || !entry_exists) {
        diags_.report("E_IO", 1, 1, entry_file_path, "readable .cai file", "could not open input file");
        return false;
    }
    const bool entry_is_file = fs::is_regular_file(entry_fs, ec);
    if (ec || !entry_is_file) {
        diags_.report("E_IO", 1, 1, entry_file_path, "readable .cai file", "input path is not a regular file");
        return false;
    }
    const fs::path canon_entry = fs::canonical(entry_fs, ec);
    if (ec) {
        diags_.report("E_IO", 1, 1, entry_file_path, "readable .cai file", "could not resolve input file path");
        return false;
    }

    const fs::path canon_root_dir = canon_entry.parent_path();
    const std::string root_cycle_label = path_to_generic_utf8(canon_entry.filename());

    // 0 = Unvisited, 1 = Visiting, 2 = Visited
    std::unordered_map<std::string, int> color;
    std::unordered_map<std::string, std::size_t> key_to_id;
    std::vector<std::string> active_keys;
    std::vector<std::string> active_labels;
    std::size_t loaded_count = 0;

    auto load_dfs = [&](auto& self,
                        const fs::path& canon_path,
                        const std::string& display_path,
                        const std::string& cycle_label,
                        bool is_root,
                        std::size_t depth) -> std::optional<std::size_t> {
        const std::string canon_key = path_to_generic_utf8(canon_path);
        const int st = color[canon_key];
        if (st == 2) {
            auto it = key_to_id.find(canon_key);
            if (it != key_to_id.end()) {
                return it->second;
            }
            return std::nullopt;
        }

        if (depth > kMaxImportDepth) {
            diags_.report_in_file(
                is_root ? std::string{} : display_path,
                "E_IMPORT",
                1,
                1,
                cycle_label,
                "import depth <= 32",
                "import nesting exceeds maximum depth (32)");
            return std::nullopt;
        }

        if (loaded_count >= kMaxImportedModules) {
            diags_.report_in_file(
                is_root ? std::string{} : display_path,
                "E_IMPORT",
                1,
                1,
                cycle_label,
                "at most 64 modules",
                "module graph exceeds maximum module limit (64)");
            return std::nullopt;
        }

        std::string source;
        if (!read_file_bytes(canon_path, source)) {
            diags_.report_in_file(
                is_root ? std::string{} : display_path,
                "E_IO",
                1,
                1,
                is_root ? entry_file_path : display_path,
                "readable .cai file",
                "could not open input file");
            return std::nullopt;
        }

        color[canon_key] = 1;
        ++loaded_count;
        active_keys.push_back(canon_key);
        active_labels.push_back(cycle_label);

        Program prog;
        {
            const DiagFileGuard file_guard(diags_, is_root ? std::string{} : display_path);
            const std::size_t errs_before = diags_.size();
            Lexer lexer(source, diags_);
            const auto tokens = lexer.tokenize();
            if (diags_.size() == errs_before) {
                Parser parser(tokens, diags_);
                prog = parser.parse_program();
            }
        }

        // Compute relative directory of this module ("" for root dir, "pkg" for "pkg/mod.cai")
        std::string rel_dir;
        if (!is_root) {
            const fs::path rel_parent = canon_path.parent_path().lexically_relative(canon_root_dir);
            const std::string rp = path_to_generic_utf8(rel_parent);
            if (!rp.empty() && rp != ".") {
                rel_dir = rp;
            }
        }

        // Normalize valid local quoted extern headers relative to root_dir (preserving invalid ones for Sema!)
        for (auto& ext : prog.externs) {
            if (!ext.header.starts_with('<') && is_valid_extern_header_path(ext.header)) {
                ext.header = normalize_local_extern_header(rel_dir, ext.header);
            }
        }

        // Resolve imports in declaration order
        std::vector<std::size_t> direct_imports;
        std::unordered_set<std::size_t> seen_direct;

        for (const auto& imp : prog.imports) {
            std::string syntax_hint;
            if (!validate_import_path_syntax(imp.path, syntax_hint)) {
                diags_.report_in_file(
                    is_root ? std::string{} : display_path,
                    "E_IMPORT",
                    imp.line,
                    imp.col,
                    imp.path,
                    "relative .cai file path",
                    std::move(syntax_hint));
                continue;
            }

            const fs::path rel_imp(imp.path);
            const fs::path candidate = canon_path.parent_path() / rel_imp;

            std::error_code imp_ec;
            const bool exists = fs::exists(candidate, imp_ec);
            if (imp_ec || !exists) {
                diags_.report_in_file(
                    is_root ? std::string{} : display_path,
                    "E_IO",
                    imp.line,
                    imp.col,
                    imp.path,
                    "existing .cai file",
                    "imported module '" + imp.path + "' not found relative to '" + cycle_label + "'");
                continue;
            }
            const bool is_file = fs::is_regular_file(candidate, imp_ec);
            if (imp_ec || !is_file) {
                diags_.report_in_file(
                    is_root ? std::string{} : display_path,
                    "E_IMPORT",
                    imp.line,
                    imp.col,
                    imp.path,
                    "regular .cai file",
                    "imported path '" + imp.path + "' is not a regular file");
                continue;
            }
            const fs::path canon_target = fs::canonical(candidate, imp_ec);
            if (imp_ec) {
                diags_.report_in_file(
                    is_root ? std::string{} : display_path,
                    "E_IO",
                    imp.line,
                    imp.col,
                    imp.path,
                    "readable .cai file",
                    "could not resolve imported module path '" + imp.path + "'");
                continue;
            }

            if (!is_contained_in_dir(canon_target, canon_root_dir)) {
                diags_.report_in_file(
                    is_root ? std::string{} : display_path,
                    "E_IMPORT",
                    imp.line,
                    imp.col,
                    imp.path,
                    "path inside project root",
                    "imported module '" + imp.path + "' resolves outside the entry file's directory");
                continue;
            }

            const std::string target_key = path_to_generic_utf8(canon_target);
            const std::string target_rel = path_to_generic_utf8(canon_target.lexically_relative(canon_root_dir));

            if (color[target_key] == 1) {
                std::size_t start_idx = 0;
                for (std::size_t i = 0; i < active_keys.size(); ++i) {
                    if (active_keys[i] == target_key) {
                        start_idx = i;
                        break;
                    }
                }
                std::string chain;
                for (std::size_t i = start_idx; i < active_labels.size(); ++i) {
                    chain += active_labels[i] + " -> ";
                }
                chain += target_rel;
                diags_.report_in_file(
                    is_root ? std::string{} : display_path,
                    "E_IMPORT",
                    imp.line,
                    imp.col,
                    chain,
                    "acyclic import graph",
                    "circular import cycle: " + chain);
                continue;
            }

            const bool target_is_root = (target_key == path_to_generic_utf8(canon_entry));
            const auto dep_id = self(self, canon_target, target_rel, target_rel, target_is_root, depth + 1);
            if (dep_id && seen_direct.insert(*dep_id).second) {
                direct_imports.push_back(*dep_id);
            }
        }

        active_keys.pop_back();
        active_labels.pop_back();
        color[canon_key] = 2;

        const std::size_t my_id = out_modules.size();
        key_to_id[canon_key] = my_id;

        const std::string src_label = is_root ? std::string{} : display_path;
        for (auto& td : prog.types) {
            td.source_file = src_label;
            td.module_id = my_id;
        }
        for (auto& ext : prog.externs) {
            ext.source_file = src_label;
            ext.module_id = my_id;
        }
        for (auto& fn : prog.functions) {
            fn.source_file = src_label;
            fn.module_id = my_id;
        }
        for (auto& t : prog.tests) {
            t.source_file = src_label;
            t.module_id = my_id;
        }

        LoadedModule mod;
        mod.id = my_id;
        mod.display_path = src_label;
        mod.rel_dir = std::move(rel_dir);
        mod.canonical_key = canon_key;
        mod.is_root = is_root;
        mod.program = std::move(prog);
        mod.direct_imports = std::move(direct_imports);
        mod.visible_ids.insert(my_id);
        for (std::size_t dep : mod.direct_imports) {
            if (dep < out_modules.size()) {
                for (std::size_t vis : out_modules[dep].visible_ids) {
                    mod.visible_ids.insert(vis);
                }
            }
        }
        out_modules.push_back(std::move(mod));
        return my_id;
    };

    (void)load_dfs(load_dfs, canon_entry, {}, root_cycle_label, /*is_root=*/true, 0);
    return !diags_.has_errors();
}

} // namespace cai
