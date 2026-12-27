#pragma once

#include <string_view>

namespace cai {

enum class GrammarFormat {
    Gbnf,
    Lark,
};

// Returns the deterministic CAI v0.5 context-free grammar in GBNF (llama.cpp / XGrammar)
// or Lark EBNF (llguidance / XGrammar / Outlines) format.
// Intended strictly for code-fence (```cai ... ```) constrained decoding (TagDispatch),
// never for constraining <think>/<thought> reasoning tokens.
[[nodiscard]] std::string_view export_cai_grammar(GrammarFormat fmt) noexcept;

} // namespace cai
