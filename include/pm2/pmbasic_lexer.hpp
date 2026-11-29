#pragma once

#include "pm2/script_decoder.hpp"

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace pm2 {

enum class PmTokenKind {
    Identifier,
    Integer,
    String,
    Text,
    Dot,
    Star,
    At,
    LeftParen,
    RightParen,
    LeftBracket,
    RightBracket,
    Comma,
    Operator,
    Newline,
    End,
};

struct PmToken {
    PmTokenKind kind{PmTokenKind::End};
    std::string lexeme;
    std::size_t line{1};
    std::size_t column{1};
};

class PmBasicLexer {
public:
    static std::vector<PmToken> lex(std::span<const std::uint8_t> source,
                                    ScriptPlatform platform);
};

std::string toString(PmTokenKind kind);

} // namespace pm2
