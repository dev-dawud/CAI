#pragma once

#include <string>
#include <string_view>

namespace cai {

enum class TokenKind {
    // Core keywords
    KwImport,
    KwType,
    KwExtern,
    KwFn,
    KwLet,
    KwIf,
    KwThen,
    KwElse,
    KwMatch,
    KwReq,
    KwEns,
    KwTest,
    KwTrue,
    KwFalse,

    // Built-in type keywords
    KwInt,
    KwFloat,
    KwBool,
    KwStr,

    // Pipeline stage keywords
    KwFilter,
    KwMap,
    KwSortBy,
    KwAny,
    KwAll,
    KwFind,
    KwSum,
    KwCount,
    KwMin,
    KwMax,
    KwFold,

    // Placeholder & identifiers & literals
    Underscore, // _
    Ident,
    IntLit,
    FloatLit,
    StrLit,

    // Delimiters & punctuation
    LParen,     // (
    RParen,     // )
    LBracket,   // [
    RBracket,   // ]
    LBrace,     // {
    RBrace,     // }
    Colon,      // :
    Semi,       // ;
    Comma,      // ,
    Pipe,       // |
    Dot,        // .
    DotDot,     // ..
    FatArrow,   // =>

    // Operators
    Assign,     // =
    EqEq,       // ==
    Bang,       // !
    BangEq,     // !=
    Lt,         // <
    LtEq,       // <=
    Gt,         // >
    GtEq,       // >=
    Plus,       // +
    Minus,      // -
    Star,       // *
    Slash,      // /
    Percent,    // %
    AmpAmp,     // &&
    PipePipe,   // ||
    Question,   // ?

    Eof,
    Invalid
};

struct Token {
    TokenKind kind = TokenKind::Invalid;
    std::string_view lexeme;
    std::string str_value; // Populated for StrLit (decoded escape sequences)
    int line = 1;
    int col = 1;
};

[[nodiscard]] std::string_view token_kind_name(TokenKind kind) noexcept;

} // namespace cai
