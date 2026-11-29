#pragma once

#include "pm2/pmbasic_lexer.hpp"

#include <cstddef>
#include <map>
#include <optional>
#include <cstdint>
#include <string>
#include <vector>

namespace pm2 {

enum class PmStatementKind {
    Empty,
    Declaration,
    Label,
    Assignment,
    If,
    Goto,
    Load,
    Return,
    Loop,
    End,
    DirectCommand,
    Call,
    Message,
    Unknown,
};

struct PmSourceLocation {
    std::string script;
    std::size_t line{1};
    std::size_t column{1};
};

struct PmStatement {
    PmStatementKind kind{PmStatementKind::Unknown};
    PmSourceLocation location;
    std::size_t indentation{};
    std::string raw;
    std::string name;
    std::vector<PmToken> tokens;
    std::vector<std::vector<PmToken>> arguments;
    std::vector<PmToken> condition;
    std::vector<PmToken> expression;
    std::vector<PmToken> inlineBody;
    // Message is also used to retain opaque numeric/data rows that belong to
    // a loaded PM-BASIC document.  Only sourceText=true is an executable
    // KOSOTEXT line; the runtime must not print retained data tables.
    bool sourceText{};
    // Physical decoded line offset, before TEXTPSTARTOFS; rebased on LOAD append.
    std::optional<std::size_t> sourceLineOffset;
};

struct PmDiagnostic {
    PmSourceLocation location;
    std::string message;
};

struct PmScript {
    std::string name;
    ScriptPlatform platform{ScriptPlatform::Pc98Japanese};
    std::vector<PmStatement> statements;
    std::map<std::string, std::size_t> labels;
    std::vector<PmDiagnostic> diagnostics;
    // Original decoded source bytes (including original newline style).
    // Absent for merged host fixtures without a known physical append point.
    std::optional<std::vector<std::uint8_t>> rawSource;
};

std::string toString(PmStatementKind kind);

} // namespace pm2
