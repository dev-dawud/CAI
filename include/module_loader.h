#pragma once

#include "ast.h"
#include "diag.h"

#include <cstddef>
#include <string>
#include <string_view>
#include <unordered_set>
#include <vector>

namespace cai {

struct LoadedModule {
    std::size_t id = 0;                          // Index in topological order (root is last)
    std::string display_path;                    // "" for root module, forward-slash relative path for imports
    std::string rel_dir;                         // Forward-slash relative dir from root_dir ("" for root dir)
    std::string canonical_key;                   // Canonical path UTF-8 string (deduplication key)
    bool is_root = false;
    Program program;
    std::vector<std::size_t> direct_imports;
    std::unordered_set<std::size_t> visible_ids; // Transitive closure of visible module IDs (includes self)

    LoadedModule() = default;
    LoadedModule(const LoadedModule&) = delete;
    LoadedModule& operator=(const LoadedModule&) = delete;
    LoadedModule(LoadedModule&&) = default;
    LoadedModule& operator=(LoadedModule&&) = default;
};

// Shared validation helper for extern header paths (also used before normalizing imported local headers).
[[nodiscard]] bool is_valid_extern_header_path(std::string_view path) noexcept;

class ModuleLoader {
public:
    explicit ModuleLoader(DiagBag& diags) noexcept;

    // Loads entry_file_path and its transitive .cai import DAG in topological order (root last).
    // Returns true iff no I/O, import, lex, or parse errors occurred.
    bool load(const std::string& entry_file_path, std::vector<LoadedModule>& out_modules);

    static constexpr std::size_t kMaxImportedModules = 64;
    static constexpr std::size_t kMaxImportDepth = 32;

private:
    DiagBag& diags_;
};

} // namespace cai
