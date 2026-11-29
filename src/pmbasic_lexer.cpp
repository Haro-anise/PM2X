#include "pm2/pmbasic_lexer.hpp"

#include <algorithm>
#include <cctype>

namespace pm2 {
namespace {

bool isIdentifierStart(std::uint8_t byte) {
    return (byte >= 'A' && byte <= 'Z') || (byte >= 'a' && byte <= 'z') ||
           byte == '_' || byte == '$';
}

bool isIdentifierContinue(std::uint8_t byte) {
    return isIdentifierStart(byte) || (byte >= '0' && byte <= '9');
}

bool isPc98Lead(std::uint8_t byte) {
    return (byte >= 0x81U && byte <= 0x9fU) ||
           (byte >= 0xe0U && byte <= 0xfcU);
}

bool isDosJohabLead(std::uint8_t byte) {
    // The DOS-K scripts use the old Johab/KSSM family. This range is used only
    // to keep a trail byte opaque to the structural lexer; actual Unicode
    // conversion is outside this lexer.
    return byte >= 0x84U && byte <= 0xd3U;
}

void appendByte(std::string& output, std::uint8_t byte) {
    output.push_back(static_cast<char>(byte));
}

} // namespace

std::vector<PmToken> PmBasicLexer::lex(std::span<const std::uint8_t> source,
                                       ScriptPlatform platform) {
    std::vector<PmToken> tokens;
    std::size_t cursor = 0;
    std::size_t line = 1;
    std::size_t column = 1;

    const auto emit = [&tokens](PmTokenKind kind, std::string lexeme,
                                std::size_t tokenLine, std::size_t tokenColumn) {
        tokens.push_back({kind, std::move(lexeme), tokenLine, tokenColumn});
    };

    while (cursor < source.size()) {
        const auto byte = source[cursor];
        if (byte == 0x1aU || byte == 0x00U) {
            break;
        }
        if (byte == '\r' || byte == '\n') {
            const auto tokenLine = line;
            const auto tokenColumn = column;
            if (byte == '\r' && cursor + 1 < source.size() && source[cursor + 1] == '\n') {
                ++cursor;
            }
            ++cursor;
            emit(PmTokenKind::Newline, "\n", tokenLine, tokenColumn);
            ++line;
            column = 1;
            continue;
        }
        if (byte == ' ' || byte == '\t') {
            ++cursor;
            ++column;
            continue;
        }
        if (byte == ';' || byte == ':') {
            while (cursor < source.size() && source[cursor] != '\r' &&
                   source[cursor] != '\n' && source[cursor] != 0x1aU && source[cursor] != 0U) {
                ++cursor;
                ++column;
            }
            continue;
        }

        const auto tokenLine = line;
        const auto tokenColumn = column;
        // DIRECT_CMND_EDTX passes the original source stream to BBTX2BUF.
        // Whitespace, case, punctuation and CR/LF in @G blocks are data.
        if (platform == ScriptPlatform::Pc98Japanese && byte == '@' &&
            cursor + 1 < source.size() && source[cursor + 1] == 'G') {
            auto end = cursor + 2;
            while (end < source.size()) {
                const auto ch = source[end];
                if (ch == 0 || ch == 0x1aU) break;
                if (isPc98Lead(ch) && end + 1 < source.size()) {
                    end += 2;
                    continue;
                }
                if (ch == '@' && end + 1 < source.size()) {
                    if (source[end + 1] == '@') break;
                    end += 2;
                    continue;
                }
                ++end;
            }
            if (end + 1 < source.size() && source[end] == '@' &&
                source[end + 1] == '@') {
                std::string raw("\"");
                raw.append(reinterpret_cast<const char*>(source.data() + cursor + 2),
                           end - cursor); // include @@ terminator
                raw.push_back('"');
                emit(PmTokenKind::Identifier, "__PM2_RAW_VISUAL", tokenLine, tokenColumn);
                emit(PmTokenKind::LeftParen, "(", tokenLine, tokenColumn);
                emit(PmTokenKind::String, std::move(raw), tokenLine, tokenColumn);
                emit(PmTokenKind::RightParen, ")", tokenLine, tokenColumn);
                const auto after = end + 2;
                while (cursor < after) {
                    if (source[cursor] == '\r' || source[cursor] == '\n') {
                        if (source[cursor] == '\r' && cursor + 1 < after &&
                            source[cursor + 1] == '\n') ++cursor;
                        ++line;
                        column = 1;
                    } else {
                        ++column;
                    }
                    ++cursor;
                }
                continue;
            }
        }
        // LINEALZE_CMD_DIRECT copies exactly two bytes, not a symbol.
        // @G with an @@ terminator was handled above as a raw text block.
        if (platform == ScriptPlatform::Pc98Japanese && byte == '@' &&
            cursor + 1 < source.size() && source[cursor + 1] >= 0x20U &&
            source[cursor + 1] < 0x80U) {
            emit(PmTokenKind::At, "@", tokenLine, tokenColumn);
            const auto command = source[cursor + 1];
            emit(command == '@' ? PmTokenKind::At :
                 (command >= '0' && command <= '9' ? PmTokenKind::Integer : PmTokenKind::Identifier),
                 std::string(1, static_cast<char>(command)), tokenLine, tokenColumn + 1);
            cursor += 2;
            column += 2;
            continue;
        }
        if (isIdentifierStart(byte)) {
            std::string value;
            while (cursor < source.size() && isIdentifierContinue(source[cursor])) {
                appendByte(value, source[cursor++]);
                ++column;
            }
            std::transform(value.begin(), value.end(), value.begin(), [](unsigned char ch) {
                return static_cast<char>(std::toupper(ch));
            });
            emit(PmTokenKind::Identifier, std::move(value), tokenLine, tokenColumn);
            continue;
        }
        if (byte >= '0' && byte <= '9') {
            std::string value;
            while (cursor < source.size() && source[cursor] >= '0' && source[cursor] <= '9') {
                appendByte(value, source[cursor++]);
                ++column;
            }
            emit(PmTokenKind::Integer, std::move(value), tokenLine, tokenColumn);
            continue;
        }
        if (byte == '"' || byte == '\'') {
            const auto quote = byte;
            std::string value;
            appendByte(value, byte);
            ++cursor;
            ++column;
            while (cursor < source.size()) {
                const auto part = source[cursor];
                // BBCOMPIL LINEGET terminates at CR; CALC_CONVERT_STRSET
                // accepts end-of-line as an implicit string terminator.
                // Leave the physical boundary for the outer lexer.
                if (part == '\r' || part == '\n' || part == 0x1aU || part == 0U) break;
                ++cursor;
                appendByte(value, part);
                ++column;
                if (part == quote) {
                    break;
                }
                const bool lead = platform == ScriptPlatform::Pc98Japanese
                                      ? isPc98Lead(part)
                                      : isDosJohabLead(part);
                if (lead && cursor < source.size() && source[cursor] != '\r' &&
                    source[cursor] != '\n' && source[cursor] != 0x1aU && source[cursor] != 0U) {
                    appendByte(value, source[cursor++]);
                    ++column;
                }
            }
            emit(PmTokenKind::String, std::move(value), tokenLine, tokenColumn);
            continue;
        }

        auto simple = [&](PmTokenKind kind) {
            std::string value(1, static_cast<char>(byte));
            ++cursor;
            ++column;
            emit(kind, std::move(value), tokenLine, tokenColumn);
        };
        if (byte == '*' && cursor + 1 < source.size() && source[cursor + 1] == '=') {
            cursor += 2;
            column += 2;
            emit(PmTokenKind::Operator, "*=", tokenLine, tokenColumn);
            continue;
        }
        switch (byte) {
        case '.': simple(PmTokenKind::Dot); continue;
        case '*': simple(PmTokenKind::Star); continue;
        case '@': simple(PmTokenKind::At); continue;
        case '(': simple(PmTokenKind::LeftParen); continue;
        case ')': simple(PmTokenKind::RightParen); continue;
        case '[': simple(PmTokenKind::LeftBracket); continue;
        case ']': simple(PmTokenKind::RightBracket); continue;
        case ',': simple(PmTokenKind::Comma); continue;
        default: break;
        }

        if (byte == '=' || byte == '<' || byte == '>' || byte == '+' ||
            byte == '-' || byte == '/' || byte == '%' || byte == '!') {
            std::string value(1, static_cast<char>(byte));
            ++cursor;
            ++column;
            if (cursor < source.size()) {
                const auto next = source[cursor];
                const bool pair = next == '=' || (next == byte && (byte == '+' || byte == '-')) ||
                                  (byte == '<' && next == '>');
                if (pair) {
                    appendByte(value, next);
                    ++cursor;
                    ++column;
                }
            }
            emit(PmTokenKind::Operator, std::move(value), tokenLine, tokenColumn);
            continue;
        }

        std::string text;
        appendByte(text, byte);
        ++cursor;
        ++column;
        const bool lead = platform == ScriptPlatform::Pc98Japanese
                              ? isPc98Lead(byte)
                              : isDosJohabLead(byte);
        if (lead && cursor < source.size() && source[cursor] != '\r' &&
            source[cursor] != '\n') {
            appendByte(text, source[cursor++]);
            ++column;
        }
        emit(PmTokenKind::Text, std::move(text), tokenLine, tokenColumn);
    }
    tokens.push_back({PmTokenKind::End, {}, line, column});
    return tokens;
}

std::string toString(PmTokenKind kind) {
    switch (kind) {
    case PmTokenKind::Identifier: return "identifier";
    case PmTokenKind::Integer: return "integer";
    case PmTokenKind::String: return "string";
    case PmTokenKind::Text: return "text";
    case PmTokenKind::Dot: return "dot";
    case PmTokenKind::Star: return "star";
    case PmTokenKind::At: return "at";
    case PmTokenKind::LeftParen: return "left-paren";
    case PmTokenKind::RightParen: return "right-paren";
    case PmTokenKind::LeftBracket: return "left-bracket";
    case PmTokenKind::RightBracket: return "right-bracket";
    case PmTokenKind::Comma: return "comma";
    case PmTokenKind::Operator: return "operator";
    case PmTokenKind::Newline: return "newline";
    case PmTokenKind::End: return "end";
    }
    return "end";
}

} // namespace pm2
