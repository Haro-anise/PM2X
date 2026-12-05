#include "pm2/pc98_asm_compile_line.hpp"
#include "pm2/pc98_asm_compile_scalar.hpp"
#include "pm2/pc98_asm_string_literal.hpp"
#include "pm2/pc98_asm_symbol_catalog.hpp"
#include "pm2/pc98_asm_define_scan.hpp"
#include "pm2/pc98_asm_jump_table.hpp"
#include "pm2/pc98_asm_string_stack.hpp"
#include "pm2/pmbasic_runtime.hpp"

#include "pm2/error.hpp"
#include "pm2/pmbasic_parser.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <cctype>
#include <cstdlib>
#include <iostream>
#include <limits>
#include <sstream>
#include <string_view>
#include <utility>

namespace pm2 {
namespace {

std::string normalize(std::string name) {
    std::transform(name.begin(), name.end(), name.begin(), [](unsigned char byte) {
        return static_cast<char>(std::toupper(byte));
    });
    return name;
}

bool sameName(std::string_view left, std::string_view right) noexcept {
    if (left.size() != right.size()) return false;
    for (std::size_t index = 0; index < left.size(); ++index) {
        const auto a = static_cast<unsigned char>(left[index]);
        const auto b = static_cast<unsigned char>(right[index]);
        if (std::toupper(a) != std::toupper(b)) return false;
    }
    return true;
}

std::int32_t signedGuestWord(std::uint16_t bits) noexcept {
    if (bits <= 0x7fffU) return static_cast<std::int32_t>(bits);
    return static_cast<std::int32_t>(bits) - 0x10000;
}

std::uint16_t guestWordBits(std::int32_t value) noexcept {
    return static_cast<std::uint16_t>(static_cast<std::uint32_t>(value));
}

// KS2TBL REG_TABLE contains the same WORD cells under REG_* and BASIC
// register spellings. Keep the host register transport in that order.
constexpr std::array<const char*, 8> sourceRegisterNames{
    "AX", "BX", "CX", "DX", "SI", "DI", "BP", "ES",
};
std::optional<std::size_t> sourceRegisterIndex(std::string_view name) {
    if (name.starts_with("REG_")) name.remove_prefix(4);
    for (std::size_t i = 0; i < sourceRegisterNames.size(); ++i)
        if (name == sourceRegisterNames[i]) return i;
    return std::nullopt;
}
// BBJUMP TEXTPUSH compares a byte offset (incremented by two) against
// KS2TBL TEXTSTACK_MXP = TEXTSTACKMAX = 32, not 32 WORD frames.
constexpr std::size_t sourceTextStackFrames = 16;

bool isSharedSourceStringBuffer(std::string_view name) {
    return name == "__PM2_STR_BUFF" || name == "__PM2_STR_VAL_BUFF";
}

std::optional<std::pair<std::uint32_t, std::uint32_t>> fixedSourceStringBuffer(
    std::string_view name) {
    if (name == "USERSTRING") return std::pair{static_cast<std::uint32_t>(kPc98UserStringAddress),
                                     static_cast<std::uint32_t>(kPc98UserStringCapacity)};
    if (name == "__PM2_STRSTACK") {
        return std::pair{static_cast<std::uint32_t>(kPc98SourceStringStackAddress),
                         static_cast<std::uint32_t>(kPc98SourceStringStackStorage)};
    }
    if (name == "__PM2_STR_BUFF") {
        return std::pair{static_cast<std::uint32_t>(kPc98SharedStrBufferAddress),
                         static_cast<std::uint32_t>(kPc98SharedStrBufferCapacity)};
    }
    if (name == "__PM2_STR_VAL_BUFF") {
        return std::pair{static_cast<std::uint32_t>(kPc98SharedStrValBufferAddress),
                         static_cast<std::uint32_t>(kPc98SharedStrValBufferCapacity)};
    }
    if (name == "__PM2_NULSTRING") {
        return std::pair{static_cast<std::uint32_t>(kPc98NullStringAddress), 2U};
    }
    if (name == "__PM2_DMY") {
        return std::pair{static_cast<std::uint32_t>(kPc98DummyStringAddress), 2U};
    }
    return std::nullopt;
}

std::string join(const std::vector<PmToken>& tokens,
                 std::size_t begin = 0,
                 std::size_t end = static_cast<std::size_t>(-1)) {
    end = std::min(end, tokens.size());
    std::string result;
    for (std::size_t i = begin; i < end; ++i) {
        result += tokens[i].lexeme;
    }
    return result;
}

std::string unquote(const std::string& value) {
    if (!value.empty() && (value.front() == '"' || value.front() == '\'')) {
        // The source compiler accepts EOL/EOS before a closing delimiter.
        const auto closing = value.size() >= 2 && value.back() == value.front();
        return value.substr(1, value.size() - 1 - (closing ? 1 : 0));
    }
    return value;
}


// Source interpreter is token based, not a raw compiled-bytecode VM.
// Refuse malformed over-limit lines rather than silently execute a different
// command after the original compiler leaves its source cursor mid-literal.
// Only proven LINEALZE_ERROR/ERROR2 cases and cached NOTCOM use this type. A host VM limitation
// (including malformed literal overflow) is NOT automatically BBERROR 107.
class SourceCompileFailure final : public Error {
public:
    using Error::Error;
};

std::string sourceCompiledLiteral(const PmToken& token, bool call) {
    const auto compiled = asm98::compileQuotedLiteral(token.lexeme, call);
    if (compiled.incompletePair || compiled.payload.size() > 255 ||
        (compiled.lengthStop && (call || compiled.consumed != token.lexeme.size())))
        throw Error("PC-98 quoted literal crosses BBCOMPIL byte-count boundary");
    return compiled.payload;
}

void appendLoadNames(std::vector<std::string>& result, const std::string& value) {
    std::size_t begin = 0;
    while (begin <= value.size()) {
        const auto comma = value.find(',', begin);
        auto name = value.substr(begin, comma - begin);
        const auto first = name.find_first_not_of(" \t");
        const auto last = name.find_last_not_of(" \t");
        if (first == std::string::npos) {
            name.clear();
        } else {
            name = name.substr(first, last - first + 1);
        }
        if (!name.empty()) {
            if (name.find('.') == std::string::npos) {
                name += ".TXT";
            }
            result.push_back(normalize(std::move(name)));
        }
        if (comma == std::string::npos) {
            break;
        }
        begin = comma + 1;
    }
}

std::vector<std::string> loadNames(const std::vector<std::string>& values) {
    std::vector<std::string> result;
    for (const auto& value : values) {
        appendLoadNames(result, value);
    }
    return result;
}

std::size_t assignmentAt(const std::vector<PmToken>& tokens) {
    std::size_t brackets = 0;
    for (std::size_t i = 1; i < tokens.size(); ++i) {
        if (tokens[i].kind == PmTokenKind::LeftBracket) {
            ++brackets;
        } else if (tokens[i].kind == PmTokenKind::RightBracket && brackets > 0) {
            --brackets;
        } else if (brackets == 0 && tokens[i].kind == PmTokenKind::Operator) {
            const auto& op = tokens[i].lexeme;
            if (op == "=" || op == "+=" || op == "-=" || op == "*=" ||
                op == "/=" || op == "++" || op == "--") {
                return i;
            }
        }
    }
    return tokens.size();
}

std::size_t referenceEnd(const std::vector<PmToken>& tokens, std::size_t begin) {
    if (begin >= tokens.size() || tokens[begin].kind != PmTokenKind::Identifier) {
        return begin;
    }
    auto end = begin + 1U;
    if (end >= tokens.size() || tokens[end].kind != PmTokenKind::LeftBracket) {
        return end;
    }
    std::size_t depth = 0;
    for (; end < tokens.size(); ++end) {
        if (tokens[end].kind == PmTokenKind::LeftBracket) {
            ++depth;
        } else if (tokens[end].kind == PmTokenKind::RightBracket) {
            if (depth == 0U) {
                return tokens.size();
            }
            --depth;
            if (depth == 0U) {
                return end + 1U;
            }
        }
    }
    return tokens.size();
}

std::vector<std::vector<PmToken>> splitCommaExpressions(
    const std::vector<PmToken>& tokens) {
    std::vector<std::vector<PmToken>> result;
    std::vector<PmToken> current;
    std::size_t parens = 0;
    std::size_t brackets = 0;
    for (const auto& token : tokens) {
        if (token.kind == PmTokenKind::Comma && parens == 0 && brackets == 0) {
            result.push_back(std::move(current));
            current.clear();
            continue;
        }
        current.push_back(token);
        if (token.kind == PmTokenKind::LeftParen) {
            ++parens;
        } else if (token.kind == PmTokenKind::RightParen && parens > 0) {
            --parens;
        } else if (token.kind == PmTokenKind::LeftBracket) {
            ++brackets;
        } else if (token.kind == PmTokenKind::RightBracket && brackets > 0) {
            --brackets;
        }
    }
    if (!current.empty() || !result.empty()) {
        result.push_back(std::move(current));
    }
    return result;
}

bool isInlineControl(std::string_view name) {
    return name == "GOTO" || name == "LOAD" || name == "RET" || name == "RETURN" || name == "LOOP" || name == "END";
}


void traceNativeIfRequested(const std::string& name,
                            const PmSourceLocation& location,
                            const PmBasicAbiState& state) {
    if (std::getenv("PM2_TRACE_NATIVE") == nullptr) {
        return;
    }
    std::cerr << "native " << location.script << ':' << location.line
              << ' ' << name
              << " ax=" << state.ax << " bx=" << state.bx
              << " cx=" << state.cx << " dx=" << state.dx
              << " args=" << state.argumentExpressions.size();
    if (!state.stringArguments.empty()) {
        std::cerr << " strings=" << state.stringArguments.front();
    }
    std::cerr << '\n';
}

// A few original PM-BASIC lines intentionally contain a short command chain,
// e.g. `IF (...) SSTATUS GOTO MAINSTART` or
// `IF (...) C1=1 LOAD("SCNSYUGO")`.  The line-oriented IR keeps the original
// token stream, so split only at unambiguous top-level command boundaries.
std::vector<std::vector<PmToken>> splitInlineCommands(
    const std::vector<PmToken>& tokens) {
    std::vector<std::vector<PmToken>> result;
    if (tokens.empty()) {
        return result;
    }
    std::vector<PmToken> current;
    std::size_t parens = 0;
    std::size_t brackets = 0;
    bool assignment = false;
    for (std::size_t index = 0; index < tokens.size(); ++index) {
        const auto& token = tokens[index];
        // BBCOMPIL::LINEALZE_CMD_DIRECT consumes @ plus one byte.
        // Keep a terminal @@ attached to a literal text fragment.
        if (parens == 0 && brackets == 0 && token.kind == PmTokenKind::At &&
            index + 1 < tokens.size()) {
            if (tokens[index + 1].kind == PmTokenKind::At && !current.empty() &&
                (current.front().kind == PmTokenKind::Text ||
                 current.front().kind == PmTokenKind::String)) {
                current.push_back(token);
                current.push_back(tokens[++index]);
                continue;
            }
            if (!current.empty()) result.push_back(std::move(current));
            current.clear(); assignment = false;
            result.push_back({token, tokens[++index]});
            continue;
        }
        bool boundary = false;
        if (token.kind == PmTokenKind::Identifier && !current.empty() &&
            parens == 0 && brackets == 0) {
            const auto previous = current.back().kind;
            const bool control = isInlineControl(token.lexeme);
            const bool parenthesizedCall =
                index + 1 < tokens.size() &&
                tokens[index + 1].kind == PmTokenKind::LeftParen;
            // GOTO/LOAD consume one target token without parentheses.  Do not
            // split between the control word and that target (for example,
            // `... SCHED_MAIN_OK GOTO SCHED_MAIN_LOOP`).
            const bool waitingForControlTarget = current.size() == 1 &&
                (current.front().lexeme == "GOTO" ||
                 current.front().lexeme == "LOOP" ||
                 current.front().lexeme == "LOAD");
            const bool plainCommand = previous == PmTokenKind::Identifier &&
                                      !assignment && !waitingForControlTarget;
            const bool afterValue = assignment &&
                (previous == PmTokenKind::Integer || previous == PmTokenKind::String ||
                 previous == PmTokenKind::Identifier ||
                 previous == PmTokenKind::RightBracket || previous == PmTokenKind::RightParen ||
                 (previous == PmTokenKind::Operator &&
                  (current.back().lexeme == "++" || current.back().lexeme == "--")));
            // After a complete parenthesized call, a new identifier begins
            // the next source command (including an assignment or bare CALL).
            // Do not depend on a whitelist of native names.
            const bool afterCall = previous == PmTokenKind::RightParen;
            boundary = control || parenthesizedCall || plainCommand || afterValue || afterCall;
        }
        // Retail KAIMONO.TXT contains IF ... text TXA(...) text
        // TXGOLD(...) text. A call's closing paren is not part of the
        // following message. Previously both suffixes were dropped by
        // callArguments(), even though the whole IF parsed successfully.
        if (!current.empty() && !assignment && parens == 0 && brackets == 0 &&
            (token.kind == PmTokenKind::Text || token.kind == PmTokenKind::String) &&
            current.front().kind == PmTokenKind::Identifier &&
            current.back().kind == PmTokenKind::RightParen)
            boundary = true;
        if (boundary) {
            result.push_back(std::move(current));
            current.clear();
            assignment = false;
        }
        current.push_back(token);
        if (token.kind == PmTokenKind::LeftParen) {
            ++parens;
        } else if (token.kind == PmTokenKind::RightParen && parens > 0) {
            --parens;
        } else if (token.kind == PmTokenKind::LeftBracket) {
            ++brackets;
        } else if (token.kind == PmTokenKind::RightBracket && brackets > 0) {
            --brackets;
        }
        if (parens == 0 && brackets == 0 && token.kind == PmTokenKind::Operator &&
            (token.lexeme == "=" || token.lexeme == "+=" || token.lexeme == "-=" ||
             token.lexeme == "*=" || token.lexeme == "/=" || token.lexeme == "++" ||
             token.lexeme == "--")) {
            assignment = true;
        }
    }
    if (!current.empty()) {
        result.push_back(std::move(current));
    }
    return result;
}

struct MessagePart {
    enum class Kind {
        Literal,
        Call,
        Directive,
    };

    Kind kind{Kind::Literal};
    std::string value;
    std::vector<std::vector<PmToken>> arguments;
};

std::vector<MessagePart> splitMessageParts(const std::vector<PmToken>& tokens, ScriptPlatform platform,
                                           const PmScript* script = nullptr) {
    std::vector<MessagePart> result;
    std::string literal;
    auto flushLiteral = [&]() {
        if (!literal.empty()) {
            result.push_back({MessagePart::Kind::Literal, std::move(literal), {}});
            literal.clear();
        }
    };

    std::size_t cursor = 0;
    while (cursor < tokens.size()) {
        const auto& token = tokens[cursor];
        if (token.kind == PmTokenKind::At && cursor + 1U < tokens.size()) {
            flushLiteral();
            const auto& command = tokens[cursor + 1U];
            result.push_back({MessagePart::Kind::Directive, command.lexeme, {}});
            cursor += 2U;
            continue;
        }
        if (token.kind == PmTokenKind::Identifier &&
            cursor + 1U < tokens.size() &&
            tokens[cursor + 1U].kind == PmTokenKind::LeftParen) {
            std::size_t end = cursor + 1U;
            std::size_t depth = 0;
            for (; end < tokens.size(); ++end) {
                if (tokens[end].kind == PmTokenKind::LeftParen) {
                    ++depth;
                } else if (tokens[end].kind == PmTokenKind::RightParen &&
                           depth > 0U && --depth == 0U) {
                    break;
                }
            }
            if (end < tokens.size()) {
                flushLiteral();
                std::vector<PmToken> callTokens(
                    tokens.begin() + static_cast<std::ptrdiff_t>(cursor),
                    tokens.begin() + static_cast<std::ptrdiff_t>(end + 1U));
                result.push_back({MessagePart::Kind::Call, token.lexeme,
                                  PmBasicParser::callArguments(callTokens, 1U, platform)});
                cursor = end + 1U;
                continue;
            }
        }

        // LINEALZE / TAG_TEXTCALL: a bare local label between two
        // Japanese text spans is executable, not a literal ASCII word.
        // Native CODE/CODE01 names have the same rule (WAIT1, WAITU).
        const auto* sourceSymbol = script && platform == ScriptPlatform::Pc98Japanese &&
                token.kind == PmTokenKind::Identifier
            ? asm98::findSourceSymbol(token.lexeme) : nullptr;
        if (script && platform == ScriptPlatform::Pc98Japanese &&
            token.kind == PmTokenKind::Identifier &&
            (script->labels.contains(token.lexeme) ||
             (sourceSymbol && sourceSymbol->segment != asm98::SourceSegment::Data))) {
            flushLiteral();
            result.push_back({MessagePart::Kind::Call, token.lexeme, {}});
            ++cursor;
            continue;
        }
        if (token.kind == PmTokenKind::String) {
            literal += unquote(token.lexeme);
        } else {
            literal += token.lexeme;
        }
        ++cursor;
    }
    flushLiteral();
    return result;
}

bool vmTraceEnabled() {
    return std::getenv("PM2_TRACE_VM") != nullptr;
}

} // namespace

PmBasicRuntime::PmBasicRuntime(NativeApi* nativeApi) : nativeApi_(nativeApi) {
    registerPc98CoreSourceGlobals(guestMemory_);
}

std::int32_t PmBasicRuntime::variable(const std::string& name) const {
    const auto key = normalize(name);
    if (platform_ == ScriptPlatform::Pc98Japanese &&
        guestMemory_.containsSymbol(key)) {
        try {
            return signedGuestWord(guestMemory_.read16(
                guestMemory_.resolveWord(key)));
        } catch (const std::exception& error) {
            throw Error("invalid PC-98 guest WORD reference " + key + ": " +
                        error.what());
        }
    }
    const auto found = variables_.find(key);
    return found == variables_.end() ? 0 : found->second;
}

void PmBasicRuntime::setNumericValue(std::string name, std::int32_t value) {
    const auto key = normalize(name);
    auto visibleValue = value;
    if (platform_ == ScriptPlatform::Pc98Japanese &&
        guestMemory_.containsSymbol(key)) {
        const auto bits = guestWordBits(value);
        try {
            guestMemory_.write16(guestMemory_.resolveWord(key), bits);
        } catch (const std::exception& error) {
            throw Error("invalid PC-98 guest WORD assignment " + key + ": " +
                        error.what());
        }
        visibleValue = signedGuestWord(bits);
    }
    variables_[key] = visibleValue;

    static constexpr std::array<std::pair<std::string_view, std::string_view>, 8>
        registerNames{{{"AX", "REG_AX"}, {"BX", "REG_BX"},
                       {"CX", "REG_CX"}, {"DX", "REG_DX"},
                       {"SI", "REG_SI"}, {"DI", "REG_DI"},
                       {"BP", "REG_BP"}, {"ES", "REG_ES"}}};
    for (const auto& [registerName, sourceName] : registerNames) {
        if (key != registerName && key != sourceName) continue;
        variables_[std::string(registerName)] = visibleValue;
        variables_[std::string(sourceName)] = visibleValue;
        if (registerName == "AX") abiState_.ax = visibleValue;
        else if (registerName == "BX") abiState_.bx = visibleValue;
        else if (registerName == "CX") abiState_.cx = visibleValue;
        else if (registerName == "DX") abiState_.dx = visibleValue;
        else if (registerName == "SI") abiState_.si = visibleValue;
        else if (registerName == "DI") abiState_.di = visibleValue;
        else if (registerName == "BP") abiState_.bp = visibleValue;
        else if (registerName == "ES") abiState_.es = visibleValue;
        break;
    }
}

void PmBasicRuntime::setVariable(std::string name, std::int32_t value) {
    const auto key = normalize(std::move(name));
    // PM-BASIC registers are a typed union in practice: assigning a number to
    // SI/DI/BP/ES invalidates a previously held string pointer.  Keep the
    // numeric and string maps separate for ordinary variables, but clear the
    // stale string view whenever the same symbol is assigned numerically.
    stringVariables_.erase(key);
    stringPointers_.erase(key);
    if (platform_ == ScriptPlatform::Pc98Japanese) {
        if (const auto reg = sourceRegisterIndex(key)) {
            const std::string canonical = sourceRegisterNames[*reg];
            stringVariables_.erase(canonical);
            stringPointers_.erase(canonical);
            stringVariables_.erase("REG_" + canonical);
            stringPointers_.erase("REG_" + canonical);
        }
    }
    if (platform_ == ScriptPlatform::Pc98Japanese) {
        std::string otherCounterName;
        if (key.size() == 2 && key.front() == 'C' && key.back() >= '1' && key.back() <= '8')
            otherCounterName = "USR_CNT" + key.substr(1);
        else if (key.size() == 8 && key.starts_with("USR_CNT") &&
                 key.back() >= '1' && key.back() <= '8')
            otherCounterName = "C" + key.substr(7);
        if (!otherCounterName.empty() && guestMemory_.containsSymbol(key) &&
            guestMemory_.containsSymbol(otherCounterName) &&
            guestMemory_.resolveWord(key) == guestMemory_.resolveWord(otherCounterName)) {
            stringVariables_.erase(otherCounterName);
            stringPointers_.erase(otherCounterName);
        }
    }
    setNumericValue(key, value);
}

void PmBasicRuntime::registerGuestWords(std::string name,
                                        PmGuestAddress address,
                                        std::uint16_t count,
                                        PmGuestLifetime lifetime) {
    guestMemory_.registerWords(std::move(name), address, count, lifetime);
}

void PmBasicRuntime::activatePlatform(ScriptPlatform platform) {
    if (platform_ && *platform_ != platform) {
        throw Error("a PM-BASIC runtime cannot mix PC-98 and DOS-K source modes");
    }
    if (platform_) return;
    platform_ = platform;
    if (platform != ScriptPlatform::Pc98Japanese) return;

    // External setup calls often seed a runtime before its first script is
    // parsed. Migrate only names in the explicit source registry; host metadata
    // (including wide counters) remains in the host map unchanged.
    const auto initialValues = variables_;
    for (const auto& [key, value] : initialValues) {
        if (guestMemory_.containsSymbol(key)) setNumericValue(key, value);
    }
    if (const auto seed = stringVariables_.find("USERSTRING"); seed != stringVariables_.end())
        setStringVariable("USERSTRING", seed->second);
}

std::optional<std::pair<std::string, std::int64_t>>
PmBasicRuntime::resolveStringStorage(const std::string& name) const {
    std::string current = normalize(name);
    std::int64_t offset = 0;
    // A malformed script must not be able to make a host checkpoint or a
    // diagnostic read loop forever through self-referential pointers.
    for (std::size_t hop = 0; hop < 64U; ++hop) {
        const auto pointer = stringPointers_.find(current);
        if (pointer == stringPointers_.end()) {
            return std::make_pair(std::move(current), offset);
        }
        offset += static_cast<std::int64_t>(pointer->second.offset);
        current = normalize(pointer->second.base);
    }
    return std::nullopt;
}

std::optional<PmBasicStringPointer> PmBasicRuntime::stringPointerFor(
    const std::string& name) const {
    const auto key = normalize(name);
    if (const auto pointer = stringPointers_.find(key);
        pointer != stringPointers_.end()) {
        return pointer->second;
    }
    if (stringVariables_.contains(key) || (platform_ == ScriptPlatform::Pc98Japanese && key == "USERSTRING")) {
        return PmBasicStringPointer{key, 0};
    }
    return std::nullopt;
}

std::string PmBasicRuntime::stringVariable(const std::string& name) const {
    const auto key = normalize(name);
    if (platform_ == ScriptPlatform::Pc98Japanese && key == "USERSTRING")
        return readSourceGuestString(guestWordBits(variable(key)));
    // An issued stack pointer is an address, not a live link to the host
    // variable from which it was copied. Read resident bytes after reuse.
    if (platform_ == ScriptPlatform::Pc98Japanese &&
        (stringVariables_.contains(key) || stringPointers_.contains(key) ||
         guestMemory_.containsCStringPointer(key))) {
        const auto address = guestWordBits(variable(key));
        // All mapped source strings are live DS bytes, including DEFSTR
        // in USER_AREA and decimal/shared buffers. A host mirror can be
        // stale after an aliased STRCOPY or raw guest write.
        if (guestMemory_.containsCStringBuffer(address))
            return guestMemory_.readCStringBuffer(address);
    }
    const auto location = resolveStringStorage(name);
    if (!location) {
        return {};
    }
    if ((!platform_ || *platform_ == ScriptPlatform::Pc98Japanese) &&
        guestMemory_.containsCStringPointer(location->first)) {
        try {
            const auto value = guestMemory_.readCStringPointer(location->first);
            const auto start = std::max<std::int64_t>(0, location->second);
            if (start >= static_cast<std::int64_t>(value.size())) return {};
            return value.substr(static_cast<std::size_t>(start));
        } catch (const std::exception& error) {
            throw Error("invalid PC-98 guest string reference " +
                        location->first + ": " + error.what());
        }
    }
    if (platform_ == ScriptPlatform::Pc98Japanese && location->first == "USERSTRING") {
        const auto address = guestWordBits(variable(key));
        return readSourceGuestString(address);
    }
    if (platform_ == ScriptPlatform::Pc98Japanese && location->first == "__PM2_VALSTR") {
        const auto found = variables_.find(location->first);
        const auto base = found == variables_.end() ? kPc98DecimalBufferAddress : guestWordBits(found->second);
        const auto offset = std::max<std::int64_t>(0, location->second);
        if (offset >= kPc98DecimalBufferCapacity) return {};
        if ((found != variables_.end() || !stringVariables_.contains(location->first)) &&
            guestMemory_.containsCStringBuffer(base))
            return guestMemory_.readCStringBuffer(static_cast<PmGuestAddress>(base+offset));
    }
    if (platform_ == ScriptPlatform::Pc98Japanese &&
        isSharedSourceStringBuffer(location->first)) {
        const auto fixed = *fixedSourceStringBuffer(location->first);
        const auto start = std::max<std::int64_t>(0, location->second);
        if (start >= fixed.second) return {};
        return guestMemory_.readCStringBuffer(static_cast<PmGuestAddress>(fixed.first + start));
    }
    if (platform_ == ScriptPlatform::Pc98Japanese &&
        stringVariables_.contains(location->first)) {
        const auto address = variables_.find(location->first);
        if (address != variables_.end()) {
            const auto bits = guestWordBits(address->second);
            if (guestMemory_.containsCStringBuffer(bits)) {
                const auto value = guestMemory_.readCStringBuffer(bits);
                const auto start = std::max<std::int64_t>(0, location->second);
                if (start >= static_cast<std::int64_t>(value.size())) return {};
                return value.substr(static_cast<std::size_t>(start));
            }
        }
    }
    const auto found = stringVariables_.find(location->first);
    if (found == stringVariables_.end()) {
        return {};
    }
    const auto start = std::max<std::int64_t>(0, location->second);
    if (start >= static_cast<std::int64_t>(found->second.size())) {
        return {};
    }
    return found->second.substr(static_cast<std::size_t>(start));
}

void PmBasicRuntime::setStringVariable(std::string name, std::string value) {
    const auto key = normalize(std::move(name));
    if (platform_ == ScriptPlatform::Pc98Japanese && key == "USERSTRING") {
        const auto address = guestWordBits(variable(key));
        if (value.size() >= kPc98UserStringCapacity)
            throw Error("PC-98 USERSTRING exceeds source buffer");
        // BBCLRUN_TAG_EQUSTR: REP MOVSB, one NUL, no tail clearing.
        for (std::size_t i = 0; i < value.size(); ++i)
            guestMemory_.write8(static_cast<PmGuestAddress>(address + i), static_cast<std::uint8_t>(value[i]));
        guestMemory_.write8(static_cast<PmGuestAddress>(address + value.size()), 0);
        stringPointers_.erase(key);
        stringVariables_[key] = std::move(value);
        return;
    }
    if (platform_ == ScriptPlatform::Pc98Japanese && key == "__PM2_VALSTR") {
        // Preserve a previously issued arena pointer in older checkpoints.
        auto address = kPc98DecimalBufferAddress;
        if (const auto old = variables_.find(key); old != variables_.end()) {
            const auto candidate = guestWordBits(old->second);
            if (guestMemory_.cStringBufferStart(candidate) == candidate &&
                (candidate == kPc98DecimalBufferAddress ||
                 (candidate >= 0xc010U && (candidate-0xc010U)%0x100U == 0)))
                address = candidate;
        }
        if (value.find('\0') == std::string::npos) value.push_back('\0');
        if (value.size() > kPc98DecimalBufferCapacity)
            throw Error("decimal BUFFER write exceeds 18 bytes");
        for (std::size_t i=0; i<value.size(); ++i)
            guestMemory_.write8(static_cast<PmGuestAddress>(address+i),
                                static_cast<std::uint8_t>(value[i]));
        stringPointers_.erase(key);
        stringVariables_[key] = guestMemory_.readCStringBuffer(address);
        setNumericValue(key, signedGuestWord(address));
        return;
    }
    if (platform_ == ScriptPlatform::Pc98Japanese && isSharedSourceStringBuffer(key)) {
        const auto fixed = *fixedSourceStringBuffer(key);
        const auto address = static_cast<PmGuestAddress>(fixed.first);
        if (value.size() >= fixed.second)
            throw Error("source string exceeds its guest buffer: " + key);
        // STRSETZ and the UNITSTR writers stop at NUL. Do not defer the
        // physical write until someone asks for SI, or zero the old tail.
        guestMemory_.writeCString(address, value);
        stringPointers_.erase(key);
        stringVariables_[key] = std::move(value);
        setNumericValue(key, signedGuestWord(address));
        return;
    }
    if ((!platform_ || *platform_ == ScriptPlatform::Pc98Japanese) &&
        guestMemory_.containsCStringPointer(key)) {
        try {
            guestMemory_.writeCStringPointer(key, value);
            const auto target = guestMemory_.read16(
                guestMemory_.resolveWord(key));
            for (auto& [existingName, existingValue] : stringVariables_) {
                if (guestMemory_.containsCStringPointer(existingName) &&
                    guestMemory_.read16(guestMemory_.resolveWord(existingName)) ==
                        target) {
                    existingValue = value;
                }
            }
            stringVariables_[key] = value;
            if (key.size() > 3U && key.ends_with("[0]")) {
                stringVariables_[key.substr(0, key.size() - 3U)] = value;
            }
        } catch (const std::exception& error) {
            throw Error("invalid PC-98 guest string assignment " + key +
                        ": " + error.what());
        }
        stringPointers_.erase(key);
        return;
    }
    if (platform_ == ScriptPlatform::Pc98Japanese &&
        stringVariables_.contains(key) && !stringPointers_.contains(key)) {
        const auto address = variables_.find(key);
        if (address != variables_.end()) {
            const auto bits = guestWordBits(address->second);
            if (guestMemory_.containsCStringBuffer(bits)) {
                try {
                    const auto fixed = fixedSourceStringBuffer(key);
                    if (fixed && bits == fixed->first) {
                        guestMemory_.writeCStringBuffer(bits, value);
                    } else {
                        guestMemory_.writeCString(bits, value);
                    }
                    stringVariables_[key] = std::move(value);
                    return;
                } catch (const std::exception& error) {
                    throw Error("invalid PC-98 source string assignment " + key +
                                ": " + error.what());
                }
            }
        }
    }
    // This is the typed string assignment operation.  A later write through a
    // pointer uses writeStringVariable() below, so direct assignment can
    // intentionally replace an old pointer held by the same symbol.
    stringPointers_.erase(key);
    stringVariables_[key] = std::move(value);
    // A string register has no useful numeric value.  Mirroring zero keeps
    // arithmetic expressions deterministic while the string callback carries
    // the actual value to natives such as STRCOPY and LOAD.
    if (key == "AX" || key == "BX" || key == "CX" || key == "DX" ||
        key == "SI" || key == "DI" || key == "BP" || key == "ES") {
        setNumericValue(key, 0);
    }
}

void PmBasicRuntime::writeStringVariable(std::string name, std::string value) {
    const auto key = normalize(std::move(name));
    if ((!platform_ || *platform_ == ScriptPlatform::Pc98Japanese) &&
        guestMemory_.containsCStringPointer(key)) {
        setStringVariable(key, std::move(value));
        return;
    }
    if (!stringPointers_.contains(key)) {
        setStringVariable(key, std::move(value));
        return;
    }
    const auto location = resolveStringStorage(key);
    if (!location) {
        throw Error("PM-BASIC string pointer chain is cyclic");
    }
    auto& buffer = stringVariables_[location->first];
    const auto offset = std::max<std::int64_t>(0, location->second);
    const auto index = static_cast<std::size_t>(offset);
    if (index > buffer.size()) {
        buffer.resize(index, ' ');
    }
    // STRCOPY behaves like a C string copy to the pointed-to address: the
    // suffix of a template buffer is discarded along with its old terminator.
    buffer.resize(index);
    buffer += std::move(value);
}

std::uint16_t PmBasicRuntime::ensureSourceStringAddress(
    const std::string& name) {
    constexpr std::uint32_t arenaBegin = 0xc010U;
    constexpr std::uint32_t slotSize = 0x100U;
    constexpr std::uint32_t slotCount = 63U;
    const auto key = normalize(name);
    if (key == "USERSTRING") return guestWordBits(variable(key));
    if (key == "__PM2_VALSTR") {
        const auto found = variables_.find(key);
        if (found != variables_.end()) {
            const auto address = guestWordBits(found->second);
            if (guestMemory_.cStringBufferStart(address) == address) return address;
        }
        // A legacy checkpoint may have a string mirror but no issued pointer.
        const auto mirror = stringVariables_.find(key);
        setStringVariable(key, mirror == stringVariables_.end() ? std::string{} : mirror->second);
        return guestWordBits(variables_.at(key));
    }
    if (isSharedSourceStringBuffer(key)) {
        const auto address = static_cast<PmGuestAddress>(fixedSourceStringBuffer(key)->first);
        // The bytes are authoritative, including writes through raw pointers.
        // Obtaining another pointer must never replay a stale host mirror.
        stringVariables_[key] = guestMemory_.readCStringBuffer(address);
        setNumericValue(key, signedGuestWord(address));
        return address;
    }
    if (const auto issued = variables_.find(key); issued != variables_.end()) {
        const auto address = guestWordBits(variable(key));
        if (guestMemory_.cStringBufferStart(address) == kPc98SourceStringStackAddress ||
            guestMemory_.cStringBufferStart(address) == kPc98UserStringAddress ||
            (address == kPc98NullStringAddress))
            return address;
        // A source WORD already containing a mapped address is passed by
        // value to STK_CALL_SET. Never replay a cached C++ string into DS.
        if (guestMemory_.containsSymbol(key) && guestMemory_.containsCStringBuffer(address))
            return address;
    }
    const auto value = stringVariables_.find(key);
    if (value == stringVariables_.end()) {
        throw Error("source string pointer has no backing variable: " + key);
    }
    const auto fixedBuffer = fixedSourceStringBuffer(key);
    const auto capacity = fixedBuffer ? fixedBuffer->second : slotSize;
    const bool hasStoredTerminator = key == "__PM2_STRSTACK" &&
        !value->second.empty() && value->second.back() == '\0';
    const auto required = value->second.size() + (hasStoredTerminator ? 0U : 1U);
    if (required > capacity) {
        throw Error("source string exceeds its guest buffer: " + key);
    }

    if (const auto existing = variables_.find(key); existing != variables_.end()) {
        const auto bits = guestWordBits(existing->second);
        if (guestMemory_.containsCStringBuffer(static_cast<PmGuestAddress>(bits))) {
            if (fixedBuffer && bits == fixedBuffer->first) {
                guestMemory_.writeCStringBuffer(
                    static_cast<PmGuestAddress>(bits), value->second);
            } else {
                guestMemory_.writeCString(static_cast<PmGuestAddress>(bits),
                                          value->second);
            }
            return bits;
        }
    }

    if (fixedBuffer) {
        const auto address = static_cast<PmGuestAddress>(fixedBuffer->first);
        if (!guestMemory_.containsCStringBuffer(address)) {
            guestMemory_.registerCStringBuffer(
                address, static_cast<std::uint16_t>(fixedBuffer->second));
        }
        guestMemory_.writeCStringBuffer(address, value->second);
        setNumericValue(key, signedGuestWord(address));
        return address;
    }

    for (std::uint32_t slot = 0; slot < slotCount; ++slot) {
        const auto candidate = arenaBegin + slot * slotSize;
        bool occupied = false;
        for (const auto& [otherName, otherValue] : stringVariables_) {
            (void)otherValue;
            if (otherName == key) continue;
            const auto other = variables_.find(otherName);
            if (other != variables_.end() &&
                guestWordBits(other->second) == candidate) {
                occupied = true;
                break;
            }
        }
        if (occupied || guestMemory_.containsCStringBuffer(
                            static_cast<PmGuestAddress>(candidate))) {
            continue;
        }
        guestMemory_.registerCStringBuffer(
            static_cast<PmGuestAddress>(candidate),
            static_cast<std::uint16_t>(slotSize));
        guestMemory_.writeCStringBuffer(
            static_cast<PmGuestAddress>(candidate), value->second);
        setNumericValue(key, signedGuestWord(
                                 static_cast<std::uint16_t>(candidate)));
        return static_cast<std::uint16_t>(candidate);
    }
    throw Error("PC-98 source string pointer arena is exhausted");
}

std::optional<std::pair<std::string, std::size_t>>
PmBasicRuntime::sourceStringLocation(std::uint16_t address) const {
    const auto target = static_cast<std::uint32_t>(address);
    for (const auto name : {std::string_view("USERSTRING"),
                            std::string_view("__PM2_STRSTACK"),
                            std::string_view("__PM2_STR_BUFF"),
                            std::string_view("__PM2_STR_VAL_BUFF")}) {
        const auto fixedBuffer = fixedSourceStringBuffer(name);
        const auto found = variables_.find(std::string(name));
        if (!fixedBuffer || found == variables_.end()) continue;
        const auto base = static_cast<std::uint32_t>(
            guestWordBits(found->second));
        if (base == fixedBuffer->first && target >= base &&
            target - base < fixedBuffer->second) {
            return std::make_pair(std::string(name),
                                  static_cast<std::size_t>(target - base));
        }
    }
    const auto targetBuffer = guestMemory_.cStringBufferStart(address);
    if (!targetBuffer) return std::nullopt;
    for (const auto& [name, value] : stringVariables_) {
        (void)value;
        const auto found = variables_.find(name);
        if (found == variables_.end()) continue;
        const auto base = static_cast<std::uint32_t>(
            guestWordBits(found->second));
        if (target < base ||
            guestMemory_.cStringBufferStart(static_cast<PmGuestAddress>(base)) != targetBuffer) {
            continue;
        }
        return std::make_pair(name,
                              static_cast<std::size_t>(target - base));
    }
    return std::nullopt;
}

std::string PmBasicRuntime::readSourceGuestString(
    std::uint16_t address) const {
    if (guestMemory_.containsCStringBuffer(address)) {
        return guestMemory_.readCStringBuffer(address);
    }
    if (const auto location = sourceStringLocation(address)) {
        const auto value = stringVariable(location->first);
        if (location->second >= value.size()) return {};
        return value.substr(location->second);
    }
    return guestMemory_.readCString(address);
}

void PmBasicRuntime::writeSourceGuestString(std::uint16_t address,
                                           std::string value) {
    if (guestMemory_.containsCStringBuffer(address)) {
        guestMemory_.writeCString(address, value);
        if (const auto location = sourceStringLocation(address)) {
            const auto base = variables_.find(location->first);
            if (base != variables_.end()) {
                stringVariables_[location->first] = guestMemory_.readCStringBuffer(
                    static_cast<PmGuestAddress>(guestWordBits(base->second)));
            }
        }
        return;
    }
    const auto location = sourceStringLocation(address);
    if (!location) {
        throw std::out_of_range("source string destination is not mapped");
    }
    auto buffer = stringVariable(location->first);
    if (location->second > buffer.size()) {
        buffer.resize(location->second, ' ');
    }
    buffer.resize(location->second);
    buffer += std::move(value);
    setStringVariable(location->first, std::move(buffer));
}

void PmBasicRuntime::setStringPointer(std::string name, std::string base,
                                      std::int32_t offset) {
    const auto key = normalize(std::move(name));
    const auto normalizedBase = normalize(std::move(base));
    stringVariables_.erase(key);
    stringPointers_[key] = PmBasicStringPointer{normalizedBase, offset};
    const auto location = resolveStringStorage(key);
    if (location && (guestMemory_.containsCStringPointer(location->first) ||
                     (platform_ == ScriptPlatform::Pc98Japanese && location->first == "USERSTRING"))) {
        const auto target = guestMemory_.read16(
            guestMemory_.resolveWord(location->first));
        setNumericValue(key, static_cast<std::uint16_t>(
                                 static_cast<std::int64_t>(target) +
                                 location->second));
    } else if (location && platform_ == ScriptPlatform::Pc98Japanese &&
               stringVariables_.contains(location->first)) {
        const auto target = ensureSourceStringAddress(location->first);
        setNumericValue(key, static_cast<std::uint16_t>(
                                 static_cast<std::int64_t>(target) +
                                 location->second));
    } else {
        setNumericValue(key, offset);
    }
}

bool PmBasicRuntime::adjustStringPointer(const std::string& name,
                                         std::int32_t delta) {
    const auto key = normalize(name);
    const auto pointer = stringPointers_.find(key);
    if (pointer == stringPointers_.end()) {
        return false;
    }
    const auto adjusted = static_cast<std::int64_t>(pointer->second.offset) +
                          static_cast<std::int64_t>(delta);
    if (adjusted < std::numeric_limits<std::int32_t>::min() ||
        adjusted > std::numeric_limits<std::int32_t>::max()) {
        throw Error("PM-BASIC string pointer offset is outside the host range");
    }
    pointer->second.offset = static_cast<std::int32_t>(adjusted);
    const auto location = resolveStringStorage(key);
    if (platform_ == ScriptPlatform::Pc98Japanese && location && location->first == "USERSTRING") {
        setNumericValue(key, static_cast<std::uint16_t>(guestWordBits(variable(key)) + delta));
        return true;
    }
    if (location && (guestMemory_.containsCStringPointer(location->first) ||
                     (platform_ == ScriptPlatform::Pc98Japanese && location->first == "USERSTRING"))) {
        const auto target = guestMemory_.read16(
            guestMemory_.resolveWord(location->first));
        setNumericValue(key, static_cast<std::uint16_t>(
                                 static_cast<std::int64_t>(target) +
                                 location->second));
    } else if (location && platform_ == ScriptPlatform::Pc98Japanese &&
               stringVariables_.contains(location->first)) {
        const auto target = ensureSourceStringAddress(location->first);
        setNumericValue(key, static_cast<std::uint16_t>(
                                 static_cast<std::int64_t>(target) +
                                 location->second));
    } else {
        setNumericValue(key, pointer->second.offset);
    }
    return true;
}

std::optional<PmBasicStringPointer> PmBasicRuntime::evaluateStringPointer(
    const std::vector<PmToken>& expression) const {
    if (expression.empty() || expression.front().kind != PmTokenKind::Identifier) {
        return std::nullopt;
    }
    const auto baseEnd = referenceEnd(expression, 0);
    if (baseEnd == 0U || baseEnd > expression.size()) {
        return std::nullopt;
    }
    const auto baseName = resolveReference(expression, 0, baseEnd);
    auto pointer = stringPointerFor(baseName);
    if (!pointer) {
        return std::nullopt;
    }
    if (baseEnd == expression.size()) {
        return pointer;
    }
    if (baseEnd + 1U > expression.size() ||
        expression[baseEnd].kind != PmTokenKind::Operator ||
        (expression[baseEnd].lexeme != "+" && expression[baseEnd].lexeme != "-")) {
        return std::nullopt;
    }
    const std::vector<PmToken> deltaTokens(
        expression.begin() + static_cast<std::ptrdiff_t>(baseEnd + 1U), expression.end());
    auto delta = static_cast<std::int64_t>(evaluate(deltaTokens));
    if (expression[baseEnd].lexeme == "-") {
        delta = -delta;
    }
    const auto adjusted = static_cast<std::int64_t>(pointer->offset) + delta;
    if (adjusted < std::numeric_limits<std::int32_t>::min() ||
        adjusted > std::numeric_limits<std::int32_t>::max()) {
        throw Error("PM-BASIC string pointer offset is outside the host range");
    }
    pointer->offset = static_cast<std::int32_t>(adjusted);
    return pointer;
}

PmGuestAddress PmBasicRuntime::reserveSourceLocalBytes(std::size_t bytes) {
    const auto words = (bytes + 1U) / 2U;
    const auto remaining = guestMemory_.read16(kPc98UserRemainingWordsWord);
    const auto address = guestMemory_.read16(kPc98UserFreeOffsetWord);
    if (words > remaining) throw Error("PC-98 source USER_AREA allocation exhausted");
    // The original can write arbitrary segmented memory after DATA corruption.
    // Fail closed outside our virtual USER_AREA rather than corrupt host tables.
    if (address < kPc98UserAreaAddress ||
        static_cast<std::size_t>(address) + words * 2U > kPc98UserAreaAddress + kPc98UserAreaCapacity)
        throw Error("PC-98 source USER_AREA offset outside virtual allocation");
    guestMemory_.write16(kPc98UserRemainingWordsWord, static_cast<std::uint16_t>(remaining - words));
    guestMemory_.write16(kPc98UserFreeOffsetWord, static_cast<std::uint16_t>(address + words * 2U));
    return address;
}

std::optional<PmGuestAddress> PmBasicRuntime::registerSourceLocalWords(
    const std::string& name, std::uint16_t count) {
    // DEF_ALLOC tests symbol bytes (including length byte and room for EOS),
    // address records, then USER_AREA WORDs, in exactly this order.
    const auto nameBytes = name.size() + 1U;
    const auto symFree = guestMemory_.read16(kPc98TchrSymbolRemainingWord);
    const auto adrFree = guestMemory_.read16(kPc98TchrAddressRemainingWord);
    const auto freeWords = guestMemory_.read16(kPc98UserRemainingWordsWord);
    const auto fail = [this](int code) -> std::optional<PmGuestAddress> {
        setVariable("FLAGERROR", code);
        return std::nullopt;
    };
    if (nameBytes >= symFree) return fail(114);
    if (adrFree == 0) return fail(115);
    if (count > freeWords) return fail(113);
    // SYMBL_SCH scans from record zero: later declarations still consume
    // capacity and DATA but do not replace the first visible address.
    const bool first = !guestMemory_.containsSymbol(name);
    const auto address = guestMemory_.read16(kPc98UserFreeOffsetWord);
    if (address < kPc98UserAreaAddress ||
        static_cast<std::size_t>(address) + count * 2U > kPc98UserAreaAddress + kPc98UserAreaCapacity)
        throw Error("PC-98 source USER_AREA offset outside virtual allocation");
    try {
        if (first) guestMemory_.registerWords(name, address, count, PmGuestLifetime::LoadLocal);
    } catch (const std::exception& error) {
        throw Error("invalid PC-98 source local " + name + ": " + error.what());
    }
    guestMemory_.write16(kPc98TchrSymbolFreeOffsetWord, static_cast<std::uint16_t>(guestMemory_.read16(kPc98TchrSymbolFreeOffsetWord) + nameBytes));
    guestMemory_.write16(kPc98TchrSymbolRemainingWord, static_cast<std::uint16_t>(symFree - nameBytes));
    guestMemory_.write16(kPc98TchrAddressFreeOffsetWord, static_cast<std::uint16_t>(guestMemory_.read16(kPc98TchrAddressFreeOffsetWord) + 4U));
    guestMemory_.write16(kPc98TchrAddressRemainingWord, static_cast<std::uint16_t>(adrFree - 1U));
    for (std::size_t i = 0; i < count; ++i)
        guestMemory_.write16(static_cast<PmGuestAddress>(address + i * 2U), 0);
    reserveSourceLocalBytes(static_cast<std::size_t>(count) * 2U);
    if (first) localSymbols_.insert(normalize(name));
    return address;
}

PmGuestAddress PmBasicRuntime::allocateSourceDefinitionString(std::string_view value) {
    // BBDEFINE: BBCMDSTR writes scratch, then c_STRLENGTH (max 255),
    // followed by the USER_FREE_FWORD check. Failure publishes DMY.
    setStringVariable("USERSTRING", std::string(value));
    const auto source = guestWordBits(variable("USERSTRING"));
    const auto length = asm98::strlength256(source, [this](auto address) {
        return guestMemory_.read8(address);
    });
    const auto bytes = (static_cast<std::size_t>(length) + 2U) & ~std::size_t{1U};
    if (length == 0 || bytes / 2U > guestMemory_.read16(kPc98UserRemainingWordsWord)) {
        setVariable("FLAGERROR", 118);
        return kPc98DummyStringAddress;
    }
    const auto address = reserveSourceLocalBytes(bytes);
    asm98::strsetz(source, address, static_cast<std::uint16_t>(length + 1U),
        [this](auto at) { return guestMemory_.read8(at); },
        [this](auto at, auto byte) { guestMemory_.write8(at, byte); });
    return address;
}

void PmBasicRuntime::allocateSourceStringStack(const std::string& target,
                                              std::string_view value) {
    // BBCOMPIL: EXT_STRINGSET checks remaining space before the zero case.
    const auto cursor = guestWordBits(variable("PM2_STRINGSTACKPNT"));
    const auto maximum = guestWordBits(variable("STRINGSTACKMAX"));
    const auto remaining = static_cast<std::uint16_t>(maximum - cursor);
    if (value.size() >= remaining) {
        setVariable(target, guestWordBits(variable("NULSTRING")));
        setVariable("FLAGERROR", 126); // BBERROR macro, not REG_AX or FLAGEXIT
        setVariable("PM2_STRINGSTACK_ERROR", 1);
        return;
    }
    if (value.empty()) {
        setVariable(target, guestWordBits(variable("NULSTRING")));
        setVariable("PM2_STRINGSTACK_ERROR", 0);
        return;
    }
    const auto address = static_cast<PmGuestAddress>(guestWordBits(variable("STRINGSTACKBUF")) + cursor);
    // MOVX DS:[BX],DI precedes ADD STRINGSTACKPNT,CX / INC.
    // Reload the live cursor: BX may address STRINGSTACKPNT itself.
    setVariable(target, address);
    setVariable("PM2_STRINGSTACKPNT", static_cast<std::uint16_t>(
        guestWordBits(variable("PM2_STRINGSTACKPNT")) + value.size() + 1U));
    for (std::size_t i = 0; i < value.size(); ++i)
        guestMemory_.write8(static_cast<PmGuestAddress>(address + i), static_cast<std::uint8_t>(value[i]));
    guestMemory_.write8(static_cast<PmGuestAddress>(address + value.size()), 0);
    setVariable("PM2_STRINGSTACK_ERROR", 0);
}

void PmBasicRuntime::assignSourceStringLiteral(const std::string& name,
                                              std::string value) {
    const auto key = normalize(name);
    if (key != "USERSTRING" && fixedSourceStringBuffer(key)) {
        setStringVariable(key, std::move(value));
        return;
    }
    allocateSourceStringStack(key, value);
    if (const auto reg = sourceRegisterIndex(key)) {
        // Raw writes may overwrite the destination REG_WORD itself. Do not
        // republish its pointer after the copy. Refresh register transport.
        abiState_.setRegister(*reg, variable(key));
        stringVariables_[sourceRegisterNames[*reg]] = variable("PM2_STRINGSTACK_ERROR") ? std::string{} : std::move(value);
        return;
    }
    if (key != "USERSTRING" && guestMemory_.containsSymbol(key)) {
        auto base = key.substr(0, key.find('['));
        if (!guestMemory_.containsCStringPointer(base))
            guestMemory_.registerCStringPointers(base);
    }
    stringPointers_.erase(key);
    stringVariables_[key] = variable("PM2_STRINGSTACK_ERROR") ? std::string{} : std::move(value);
}

void PmBasicRuntime::syncAbiVariables() {
    const auto registers = abiState_.registers();
    static constexpr std::array<const char*, 8> names{
        "AX", "BX", "CX", "DX", "SI", "DI", "BP", "ES",
    };
    for (std::size_t index = 0; index < registers.size(); ++index) {
        // A register can be either a numeric PM-BASIC value or a pointer into
        // the string arena.  Native calls mutate the ABI registers directly,
        // so discard an old pointer view when the numeric register changed;
        // otherwise a later `MAP_X=BX`/arithmetic expression could be
        // misclassified as a string assignment.  A native that deliberately
        // returns a string pointer keeps the same numeric offset and its
        // pointer view remains intact.
        const auto previous = variables_.find(names[index]);
        if (previous == variables_.end() || previous->second != registers[index]) {
            stringVariables_.erase(names[index]);
            stringPointers_.erase(names[index]);
        }
        setNumericValue(names[index], registers[index]);
    }
}

std::string PmBasicRuntime::resolveReference(const std::vector<PmToken>& tokens,
                                             std::size_t begin,
                                             std::size_t end) const {
    if (begin >= end || tokens[begin].kind != PmTokenKind::Identifier) {
        throw Error("PM-BASIC reference does not begin with an identifier");
    }
    auto key = tokens[begin].lexeme;
    ++begin;
    if (begin < end && tokens[begin].kind == PmTokenKind::LeftBracket) {
        const auto innerBegin = begin + 1;
        std::size_t close = innerBegin;
        std::size_t depth = 1;
        for (; close < end; ++close) {
            if (tokens[close].kind == PmTokenKind::LeftBracket) {
                ++depth;
            } else if (tokens[close].kind == PmTokenKind::RightBracket && --depth == 0) {
                break;
            }
        }
        if (close >= end) {
            throw Error("PM-BASIC array reference has no closing bracket");
        }
        if (close + 1 != end) {
            throw Error("unconsumed tokens after PM-BASIC array reference");
        }
        std::vector<PmToken> index(tokens.begin() + static_cast<std::ptrdiff_t>(innerBegin),
                                   tokens.begin() + static_cast<std::ptrdiff_t>(close));
        const bool sourceArray = platform_ == ScriptPlatform::Pc98Japanese &&
                                 guestMemory_.containsSymbol(key);
        if (sourceArray && index.size() == 1 &&
            index.front().kind == PmTokenKind::Identifier) {
            const auto symbol = normalize(index.front().lexeme);
            if (!guestMemory_.containsSymbol(symbol) && !variables_.contains(symbol))
                throw Error("undefined PC-98 array index: " + symbol);
        }
        auto element = evaluate(index);
        if (sourceArray) {
            // BBSTRDIM_GET / TAG_DIM doubles the WORD index in place.
            // Bit 15 is discarded before the byte offset is added.
            element = guestWordBits(element) & 0x7fffU;
        }
        key += '[' + std::to_string(element) + ']';
    } else if (begin != end) {
        throw Error("unconsumed tokens after PM-BASIC scalar reference");
    }
    return key;
}

namespace {
// Keep the host's numeric IR deterministic. An out-of-range intermediate
// must not invoke signed-overflow UB or silently corrupt retail state.
std::int32_t checkedPmInt(std::int64_t value, const char* context) {
    if (value < std::numeric_limits<std::int32_t>::min() ||
        value > std::numeric_limits<std::int32_t>::max()) {
        throw Error(std::string("PM-BASIC numeric overflow in ") + context);
    }
    return static_cast<std::int32_t>(value);
}

std::int32_t checkedPmDivide(std::int32_t lhs, std::int32_t rhs, const char* context) {
    if (rhs == 0) throw Error(std::string("division by zero in PM-BASIC ") + context);
    return checkedPmInt(static_cast<std::int64_t>(lhs) / rhs, context);
}

std::int32_t checkedPc98Divide(std::int32_t lhs, std::int32_t rhs,
                               const char* context, bool memoryDivisor) {
    const auto dividend = signedGuestWord(guestWordBits(lhs));
    const auto divisor = signedGuestWord(guestWordBits(rhs));
    if (divisor == 0) {
        // BBCOMPIL advances past the memory operand before JCXZ.
        // Its immediate-zero dispatch leaves the operand in the bytecode stream.
        if (memoryDivisor) return dividend;
        throw Error(std::string("division by zero in PM-BASIC ") + context);
    }
    if (dividend == -32768 && divisor == -1) {
        throw Error(std::string("16-bit division overflow in PM-BASIC ") + context);
    }
    return dividend / divisor;
}

std::int32_t wrapPc98Word(std::int64_t value) noexcept {
    return signedGuestWord(static_cast<std::uint16_t>(value));
}
} // namespace

std::int32_t PmBasicRuntime::readOperand(const std::vector<PmToken>& expression,
                                         std::size_t& cursor) const {
    bool negative = false;
    if (cursor < expression.size() && expression[cursor].kind == PmTokenKind::Operator &&
        (expression[cursor].lexeme == "+" || expression[cursor].lexeme == "-")) {
        negative = expression[cursor].lexeme == "-";
        ++cursor;
    }
    if (cursor >= expression.size()) {
        throw Error("PM-BASIC expression ends before an operand");
    }
    std::int32_t value = 0;
    if (expression[cursor].kind == PmTokenKind::Integer) {
        const auto& literal = expression[cursor].lexeme;
        std::int64_t parsed = 0;
        const auto [end, status] = std::from_chars(literal.data(),
                                                   literal.data() + literal.size(), parsed);
        if (status != std::errc{} || end != literal.data() + literal.size() ||
            parsed < 0 || parsed > static_cast<std::int64_t>(
                std::numeric_limits<std::int32_t>::max()) + (negative ? 1LL : 0LL)) {
            throw Error("PM-BASIC integer is outside the modern IR range");
        }
        // A negative literal may legitimately be INT32_MIN.
        value = negative ? checkedPmInt(-parsed, "numeric literal")
                         : static_cast<std::int32_t>(parsed);
        negative = false;
        ++cursor;
    } else if (expression[cursor].kind == PmTokenKind::Identifier) {
        const auto begin = cursor;
        ++cursor;
        if (cursor < expression.size() && expression[cursor].kind == PmTokenKind::LeftBracket) {
            std::size_t depth = 0;
            do {
                if (expression[cursor].kind == PmTokenKind::LeftBracket) {
                    ++depth;
                } else if (expression[cursor].kind == PmTokenKind::RightBracket) {
                    --depth;
                }
                ++cursor;
            } while (cursor < expression.size() && depth > 0);
        }
        value = variable(resolveReference(expression, begin, cursor));
    } else if (expression[cursor].kind == PmTokenKind::String) {
        throw Error("string literal used in numeric PM-BASIC expression");
    } else {
        throw Error("unsupported operand token: " + toString(expression[cursor].kind));
    }
    return negative ? checkedPmInt(-static_cast<std::int64_t>(value), "unary sign")
                    : value;
}

std::int32_t PmBasicRuntime::evaluate(const std::vector<PmToken>& expression,
                                        bool wordDestination) const {
    std::size_t cursor = 0;

    if (expression.empty()) {
        return 0;
    }
    const bool sourceWordExpression =
        platform_ == ScriptPlatform::Pc98Japanese &&
        (wordDestination ||
         std::any_of(expression.begin(), expression.end(), [this](const PmToken& token) {
             return token.kind == PmTokenKind::Identifier &&
                    guestMemory_.containsSymbol(token.lexeme);
         }));
    auto result = readOperand(expression, cursor);
    while (cursor < expression.size()) {
        auto operation = expression[cursor].lexeme;
        if (expression[cursor].kind == PmTokenKind::Star) {
            operation = "*";
        } else if (expression[cursor].kind != PmTokenKind::Operator) {
            throw Error("expected a PM-BASIC arithmetic operator");
        }
        ++cursor;
        const auto rhsStart = cursor;
        const auto rhs = readOperand(expression, cursor);
        if (operation == "+") {
            const auto value = static_cast<std::int64_t>(result) + rhs;
            result = sourceWordExpression ? wrapPc98Word(value)
                                          : checkedPmInt(value, "addition");
        } else if (operation == "-") {
            const auto value = static_cast<std::int64_t>(result) - rhs;
            result = sourceWordExpression ? wrapPc98Word(value)
                                          : checkedPmInt(value, "subtraction");
        } else if (operation == "*") {
            const auto value = static_cast<std::int64_t>(result) * rhs;
            result = sourceWordExpression ? wrapPc98Word(value)
                                          : checkedPmInt(value, "multiplication");
        } else if (operation == "/") {
            result = sourceWordExpression
                         ? checkedPc98Divide(result, rhs, "expression",
                                            expression[rhsStart].kind == PmTokenKind::Identifier)
                         : checkedPmDivide(result, rhs, "expression");
        } else if (operation == "%") {
            if (sourceWordExpression) {
                const auto dividend = signedGuestWord(guestWordBits(result));
                const auto divisor = signedGuestWord(guestWordBits(rhs));
                if (divisor == 0) throw Error("modulo by zero in PM-BASIC expression");
                if (dividend == -32768 && divisor == -1) {
                    throw Error("16-bit division overflow in PM-BASIC modulo");
                }
                result = dividend % divisor;
            } else {
                if (rhs == 0) throw Error("modulo by zero in PM-BASIC expression");
                result = checkedPmInt(static_cast<std::int64_t>(result) % rhs, "modulo");
            }
        } else {
            throw Error("unsupported PM-BASIC arithmetic operator: " + operation);
        }
    }
    return result;
}

std::string PmBasicRuntime::evaluateString(
    const std::vector<PmToken>& expression) const {
    // Strings are Shift-JIS byte sequences in PC-98 retail scripts. Preserve
    // bytes and only concatenate when each term is genuinely string-typed.
    std::string value;
    std::size_t cursor = 0;
    while (cursor < expression.size()) {
        if (cursor != 0) {
            if (expression[cursor].kind != PmTokenKind::Operator ||
                expression[cursor].lexeme != "+") {
                throw Error("unsupported PM-BASIC string operator");
            }
            ++cursor;
            if (cursor == expression.size()) {
                throw Error("PM-BASIC string expression ends with +");
            }
        }
        if (expression[cursor].kind == PmTokenKind::String) {
            value += unquote(expression[cursor++].lexeme);
        } else if (expression[cursor].kind == PmTokenKind::Identifier) {
            const auto end = referenceEnd(expression, cursor);
            if (end <= cursor || end > expression.size()) {
                throw Error("malformed PM-BASIC string reference");
            }
            const auto name = resolveReference(expression, cursor, end);
            const auto key = normalize(name);
            if (!stringVariables_.contains(key) && !stringPointers_.contains(key)) {
                throw Error("uninitialized/non-string PM-BASIC string reference: " + key);
            }
            value += stringVariable(name);
            cursor = end;
        } else {
            throw Error("unsupported PM-BASIC string operand: " +
                        toString(expression[cursor].kind));
        }
    }
    if (expression.empty()) throw Error("empty PM-BASIC string expression");
    return value;
}

bool PmBasicRuntime::isStringExpression(
    const std::vector<PmToken>& expression) const {
    if (expression.empty()) return false;
    std::size_t cursor = 0;
    while (cursor < expression.size()) {
        if (cursor != 0) {
            if (expression[cursor].kind != PmTokenKind::Operator ||
                expression[cursor].lexeme != "+") return false;
            ++cursor;
            if (cursor == expression.size()) return false;
        }
        if (expression[cursor].kind == PmTokenKind::String) {
            ++cursor;
        } else if (expression[cursor].kind == PmTokenKind::Identifier) {
            const auto end = referenceEnd(expression, cursor);
            if (end <= cursor || end > expression.size()) return false;
            const auto key = normalize(resolveReference(expression, cursor, end));
            if (!stringVariables_.contains(key) && !stringPointers_.contains(key)) {
                return false;
            }
            cursor = end;
        } else {
            return false;
        }
    }
    return true;
}

bool PmBasicRuntime::evaluateCondition(const std::vector<PmToken>& condition) const {
    // Retail IF is OR of parenthesized groups; predicates within one group
    // are ANDed. Never skip an unexpected token or turn a string into 0.
    std::size_t cursor = 0;
    bool sawGroup = false;
    bool anyGroup = false;
    const auto takeOperand = [&](std::size_t& pos) {
        const auto start = pos;
        if (pos < condition.size() && condition[pos].kind == PmTokenKind::Operator &&
            (condition[pos].lexeme == "+" || condition[pos].lexeme == "-")) {
            ++pos;
        }
        if (pos >= condition.size()) throw Error("IF operand missing");
        if (condition[pos].kind == PmTokenKind::Identifier) {
            pos = referenceEnd(condition, pos);
        } else if (condition[pos].kind == PmTokenKind::Integer ||
                   condition[pos].kind == PmTokenKind::String) {
            ++pos;
        } else {
            throw Error("unsupported IF operand: " + toString(condition[pos].kind));
        }
        if (pos <= start || pos > condition.size()) throw Error("invalid IF operand");
        return std::vector<PmToken>(condition.begin() + static_cast<std::ptrdiff_t>(start),
                                    condition.begin() + static_cast<std::ptrdiff_t>(pos));
    };
    while (cursor < condition.size()) {
        if (condition[cursor].kind != PmTokenKind::LeftParen) {
            throw Error("unexpected token outside IF condition group: " +
                        condition[cursor].lexeme);
        }
        sawGroup = true;
        ++cursor;
        bool group = true;
        bool sawPredicate = false;
        while (cursor < condition.size() &&
               condition[cursor].kind != PmTokenKind::RightParen) {
            const auto lhsTokens = takeOperand(cursor);
            sawPredicate = true;
            bool predicate = false;
            if (cursor < condition.size() && condition[cursor].kind == PmTokenKind::Operator &&
                condition[cursor].lexeme != "+" && condition[cursor].lexeme != "-") {
                auto operation = condition[cursor++].lexeme;
                if (operation == "=" && cursor < condition.size() &&
                    condition[cursor].kind == PmTokenKind::Operator &&
                    (condition[cursor].lexeme == "<" || condition[cursor].lexeme == ">")) {
                    operation = condition[cursor++].lexeme == "<" ? "<=" : ">=";
                }
                const auto rhsTokens = takeOperand(cursor);
                // IF_COND_* compares DS WORDs, including WORDs which happen
                // to contain string addresses. A host string mirror is not a
                // type tag in the source VM. Keep textual comparisons only
                // for the separate compatibility dialect/unregistered names.
                const auto isSourceWordOperand = [this](const std::vector<PmToken>& expr) {
                    if (platform_ != ScriptPlatform::Pc98Japanese || expr.empty()) return false;
                    std::size_t pos = 0;
                    if (expr[pos].kind == PmTokenKind::Operator &&
                        (expr[pos].lexeme == "+" || expr[pos].lexeme == "-")) ++pos;
                    if (pos >= expr.size()) return false;
                    if (expr[pos].kind == PmTokenKind::Integer) return pos + 1 == expr.size();
                    return expr[pos].kind == PmTokenKind::Identifier &&
                           guestMemory_.containsSymbol(expr[pos].lexeme);
                };
                const bool sourceWordComparison = isSourceWordOperand(lhsTokens) &&
                                                  isSourceWordOperand(rhsTokens);
                if (!sourceWordComparison &&
                    (isStringExpression(lhsTokens) || isStringExpression(rhsTokens))) {
                    if (operation != "=" && operation != "<>" && operation != "!=" && operation != "!") {
                        throw Error("unsupported PM-BASIC string comparison: " + operation);
                    }
                    // An as-yet-uninitialized string variable can be compared
                    // to a literal; its source-compatible value is empty.
                    const auto asString = [&](const std::vector<PmToken>& expr) {
                        if (isStringExpression(expr)) return evaluateString(expr);
                        if (expr.size() == 1 && expr[0].kind == PmTokenKind::Identifier &&
                            !variables_.contains(normalize(expr[0].lexeme))) return std::string{};
                        throw Error("mixed numeric/string comparison in PM-BASIC IF");
                    };
                    const bool equal = asString(lhsTokens) == asString(rhsTokens);
                    predicate = (operation == "=") ? equal : !equal;
                } else {
                    auto lhs = evaluate(lhsTokens);
                    auto rhs = evaluate(rhsTokens);
                    const auto hasGuestWord = [this](
                        const std::vector<PmToken>& expression) {
                        return std::any_of(expression.begin(), expression.end(),
                            [this](const PmToken& token) {
                                return token.kind == PmTokenKind::Identifier &&
                                       guestMemory_.containsSymbol(token.lexeme);
                            });
                    };
                    if (platform_ == ScriptPlatform::Pc98Japanese &&
                        (hasGuestWord(lhsTokens) || hasGuestWord(rhsTokens))) {
                        lhs = signedGuestWord(guestWordBits(lhs));
                        rhs = signedGuestWord(guestWordBits(rhs));
                    }
                    if (operation == "=") predicate = lhs == rhs;
                    else if (operation == "<") predicate = lhs < rhs;
                    else if (operation == ">") predicate = lhs > rhs;
                    else if (operation == "<=") predicate = lhs <= rhs;
                    else if (operation == ">=") predicate = lhs >= rhs;
                    else if (operation == "<>" || operation == "!=" || operation == "!") predicate = lhs != rhs;
                    else throw Error("unsupported PM-BASIC comparison: " + operation);
                }
            } else {
                predicate = evaluate(lhsTokens) != 0;
            }
            group = group && predicate;
        }
        if (!sawPredicate || cursor >= condition.size() ||
            condition[cursor].kind != PmTokenKind::RightParen) {
            throw Error("PM-BASIC IF has an empty/unclosed condition group");
        }
        ++cursor;
        anyGroup = anyGroup || group;
    }
    if (!sawGroup) throw Error("PM-BASIC IF has no condition group");
    return anyGroup;
}

void PmBasicRuntime::executeAssignment(const PmStatement& statement) {
    if (statement.expression.empty()) {
        throw Error("PM-BASIC assignment is missing its operator");
    }
    const auto operation = statement.expression.front().lexeme;
    std::vector<PmToken> rhs(statement.expression.begin() + 1,
                             statement.expression.end());
    if (!rhs.empty() && (operation == "++" || operation == "--")) {
        throw Error("unconsumed tokens after PM-BASIC increment/decrement");
    }
    const auto assignment = statement.tokens.size() - statement.expression.size();
    const auto target = resolveReference(statement.tokens, 0, assignment);
    if (rhs.empty() && operation != "++" && operation != "--") {
        if (platform_ == ScriptPlatform::Pc98Japanese && guestMemory_.containsSymbol(target) &&
            (operation == "=" || operation == "+=" || operation == "-=" ||
             operation == "*=" || operation == "/=")) {
            // CALC_CONVERT_5 -> SYMBOLGET length zero -> LINEALZE_ERROR.
            setVariable("FLAGERROR", 107);
            throw SourceCompileFailure("BBERROR 107: missing assignment operand");
        }
        throw Error("PM-BASIC assignment is missing its right-hand operand");
    }
    const auto current = variable(target);
    if (operation == "++") {
        if (adjustStringPointer(target, 1)) {
            return;
        }
        setVariable(target, checkedPmInt(static_cast<std::int64_t>(current) + 1, "increment"));
    } else if (operation == "--") {
        if (adjustStringPointer(target, -1)) {
            return;
        }
        setVariable(target, checkedPmInt(static_cast<std::int64_t>(current) - 1, "decrement"));
    } else {
        if (operation == "=") {
            const auto pointer = evaluateStringPointer(rhs);
            const auto targetKey = normalize(target);
            if (pointer && platform_ == ScriptPlatform::Pc98Japanese &&
                guestMemory_.containsSymbol(targetKey) &&
                (localSymbols_.contains(targetKey.substr(0, targetKey.find('['))) ||
                 (rhs.front().kind == PmTokenKind::Identifier &&
                  guestMemory_.containsSymbol(rhs.front().lexeme)))) {
                // The source expression evaluates to the actual 16-bit guest
                // pointer held by its register/word.  Keep using that address
                // across LOAD boundaries: a symbolic base can be a local
                // array element whose host-side string alias was correctly
                // discarded when its source scope ended, while the original
                // 8086 register still contains the address (e.g. DI after a
                // missing save-slot check leaves DI untouched).
                const auto address = static_cast<PmGuestAddress>(
                    guestWordBits(evaluate(rhs)));
                // A source WORD assignment copies the address, including
                // resident counters C1..C8, not just LOAD-local variables.
                // Do not allocate a second string or keep a symbolic alias
                // to a WORD that can subsequently be reassigned.
                setVariable(targetKey, address);
                if (guestMemory_.containsCStringBuffer(address))
                    stringVariables_[targetKey] = readSourceGuestString(address);
                return;
            }
            const auto baseEnd = referenceEnd(rhs, 0);
            const auto pointerArithmetic =
                baseEnd < rhs.size() &&
                rhs[baseEnd].kind == PmTokenKind::Operator &&
                (rhs[baseEnd].lexeme == "+" || rhs[baseEnd].lexeme == "-");
            const auto pointerTarget = targetKey == "AX" || targetKey == "BX" ||
                                       targetKey == "CX" || targetKey == "DX" ||
                                       targetKey == "SI" || targetKey == "DI" ||
                                       targetKey == "BP" || targetKey == "ES" ||
                                       stringPointers_.contains(targetKey);
            if (pointer && ((pointerArithmetic && !isStringExpression(rhs)) ||
                            pointerTarget)) {
                if (platform_ == ScriptPlatform::Pc98Japanese) {
                    const auto address = guestWordBits(evaluate(rhs));
                    if (guestMemory_.cStringBufferStart(address) == kPc98SourceStringStackAddress ||
                        guestMemory_.cStringBufferStart(address) == kPc98UserStringAddress ||
                        (address == kPc98NullStringAddress)) {
                        setNumericValue(targetKey, address);
                        stringPointers_.erase(targetKey);
                        stringVariables_[targetKey] = readSourceGuestString(address);
                        return;
                    }
                }
                setStringPointer(target, pointer->base, pointer->offset);
                return;
            }
        }
        if (operation == "=" && isStringExpression(rhs)) {
            auto value = platform_ == ScriptPlatform::Pc98Japanese && rhs.size() == 1 &&
                         rhs.front().kind == PmTokenKind::String
                ? sourceCompiledLiteral(rhs.front(), false) : evaluateString(rhs);
            if (platform_ == ScriptPlatform::Pc98Japanese) {
                assignSourceStringLiteral(target, std::move(value));
            } else {
                setStringVariable(target, std::move(value));
            }
            return;
        }
        if (operation == "+=" && isStringExpression(rhs) &&
            !(platform_ == ScriptPlatform::Pc98Japanese &&
              guestMemory_.containsSymbol(target) &&
              std::none_of(rhs.begin(), rhs.end(), [](const PmToken& token) {
                  return token.kind == PmTokenKind::String;
              }))) {
            setStringVariable(target, stringVariable(target) + evaluateString(rhs));
            return;
        }
        const bool sourceWord = platform_ == ScriptPlatform::Pc98Japanese &&
                                guestMemory_.containsSymbol(target);
        // CALC_CONVERT_S_MEMORY first loads the destination WORD into
        // VALUE, then emits every operator/operand from left to right.
        // A*=B+C therefore means (A*B)+C, not A*(B+C).
        if (sourceWord && (operation == "+=" || operation == "-=" ||
                           operation == "*=" || operation == "/=")) {
            std::vector<PmToken> accumulator(statement.tokens.begin(),
                statement.tokens.begin() + static_cast<std::ptrdiff_t>(assignment));
            auto op = statement.expression.front();
            op.lexeme.resize(1);
            accumulator.push_back(std::move(op));
            accumulator.insert(accumulator.end(), rhs.begin(), rhs.end());
            setVariable(target, evaluate(accumulator, true));
            return;
        }
        const auto value = evaluate(rhs, sourceWord);
        if (operation == "=") {
            setVariable(target, value);
            // A DEFTBL (or other registered resident string-pointer WORD)
            // assignment copies the address, not the bytes. Keep the native
            // string view as well for source consumers such as PROFILE and
            // ITEMPRN, which read IGRP_TBL3 / ITEMID_TBL4 as text.
            if (platform_ == ScriptPlatform::Pc98Japanese &&
                rhs.front().kind == PmTokenKind::Identifier &&
                referenceEnd(rhs, 0) == rhs.size() &&
                guestMemory_.containsCStringPointer(resolveReference(rhs, 0, rhs.size()))) {
                const auto address = static_cast<PmGuestAddress>(guestWordBits(value));
                if (guestMemory_.containsCStringBuffer(address))
                    stringVariables_[normalize(target)] = readSourceGuestString(address);
            }
        } else if (operation == "+=") {
            setVariable(target, checkedPmInt(static_cast<std::int64_t>(current) + value, "assignment += "));
        } else if (operation == "-=") {
            setVariable(target, checkedPmInt(static_cast<std::int64_t>(current) - value, "assignment -= "));
        } else if (operation == "*=") {
            const auto product = static_cast<std::int64_t>(current) * value;
            setVariable(target, sourceWord ? wrapPc98Word(product)
                                           : checkedPmInt(product, "assignment *="));
        } else if (operation == "/=") {
            const bool memoryDivisor = rhs.front().kind == PmTokenKind::Identifier &&
                                       referenceEnd(rhs, 0) == rhs.size();
            setVariable(target, sourceWord
                                    ? checkedPc98Divide(current, value, "assignment", memoryDivisor)
                                    : checkedPmDivide(current, value, "assignment"));
        } else {
            throw Error("unsupported PM-BASIC assignment operator: " + operation);
        }
    }
}

void PmBasicRuntime::bindSourceArguments(
    const std::vector<std::vector<PmToken>>& arguments) {
    static constexpr std::array<const char*, 8> registerNames{
        "AX", "BX", "CX", "DX", "SI", "DI", "BP", "ES",
    };
    abiState_.stringArguments.clear();
    abiState_.argumentExpressions.clear();
    abiState_.yield = false;
    abiState_.yieldReason.clear();
    abiState_.repeatOnYield = false;

    // Validate host bounds before any operand changes REG_TABLE or USERSTRING.
    std::size_t numericCount = 0;
    for (const auto& argument : arguments) {
        if (!argument.empty() && argument.front().kind == PmTokenKind::String) {
            if (argument.size() == 1) (void)sourceCompiledLiteral(argument.front(), true);
        } else if (++numericCount > registerNames.size() + 8U) {
            throw Error("PC-98 CALL has more than 16 numeric operands");
        }
    }
    std::size_t numericSlot = 0;
    for (const auto& argument : arguments) {
        abiState_.argumentExpressions.push_back(join(argument));
        if (!argument.empty() &&
            argument.front().kind == PmTokenKind::Identifier) {
            const auto stringName = normalize(argument.front().lexeme);
            if (stringVariables_.contains(stringName) &&
                !guestMemory_.containsCStringPointer(stringName)) {
                (void)ensureSourceStringAddress(stringName);
            }
        }
        // BBCOMPIL's call binder tags an operand as a string only when its
        // source spelling begins with a quote.  A variable holding string
        // bytes is still a numeric WORD argument and consumes the next slot.
        if (!argument.empty() && argument.front().kind == PmTokenKind::String) {
            const auto value = argument.size() == 1
                ? sourceCompiledLiteral(argument.front(), true) : evaluateString(argument);
            abiState_.stringArguments.push_back(value);
            // All call literals share USERSTRING.  Every later literal
            // replaces its bytes and reuses the same SI pointer; literals do
            // not consume a REG_TABLE argument slot.
            const auto address = guestWordBits(variable("USERSTRING"));
            setVariable("SI", address); // publish SI before REP MOVSB
            setStringVariable("USERSTRING", value);
            stringVariables_["SI"] = value;
            continue;
        }

        const auto value = evaluate(argument);
        if (numericSlot < registerNames.size()) {
            setVariable(registerNames[numericSlot], value);
        } else {
            setVariable("USR_CNT" + std::to_string(
                            numericSlot - registerNames.size() + 1U),
                        value);
        }
        ++numericSlot;
    }
}

NativeCallTrace PmBasicRuntime::makeNativeCall(
    const std::string& name,
    const std::vector<std::vector<PmToken>>& arguments,
    const PmSourceLocation& location,
    bool bindArguments) {
    const bool sourcePc98 = platform_ == ScriptPlatform::Pc98Japanese;
    const bool rawVisual = sourcePc98 && name == "__PM2_RAW_VISUAL";
    if (rawVisual) {
        // DIRECT_CMND_EDTX uses TEXTPOFS, not USERSTRING or REG_TABLE.
        if (arguments.size() != 1 || arguments.front().size() != 1 ||
            arguments.front().front().kind != PmTokenKind::String) {
            throw Error("invalid raw visual text block");
        }
        abiState_.stringArguments = {unquote(arguments.front().front().lexeme)};
        abiState_.argumentExpressions = {"<RAW_VISUAL_TEXT>"};
        abiState_.yield = false;
        abiState_.yieldReason.clear();
        abiState_.repeatOnYield = false;
    } else if (sourcePc98 && bindArguments) {
        bindSourceArguments(arguments);
    }
    if (sourcePc98) {
        // A raw DS write or a register alias may have changed REG_TABLE
        // since the previous native. The guest WORDs are authoritative.
        for (std::size_t i = 0; i < sourceRegisterNames.size(); ++i)
            abiState_.setRegister(i, variable(sourceRegisterNames[i]));
    }
    NativeCallTrace trace;
    trace.location = location;
    trace.name = name;
    trace.abi = abiState_;
    trace.abi.sourceScript = location.script;
    trace.abi.sourceLine = location.line;
    trace.abi.sourceColumn = location.column;
    trace.abi.callOrigin = sourcePc98 && !rawVisual ? PmBasicAbiCallOrigin::Source
                                      : PmBasicAbiCallOrigin::HostGenerated;
    trace.abi.readVariable = [this](const std::string& variableName) {
        return variable(variableName);
    };
    trace.abi.writeVariable = [this](std::string variableName, std::int32_t value) {
        setVariable(std::move(variableName), value);
    };
    trace.abi.readStringVariable = [this](const std::string& variableName) {
        return stringVariable(variableName);
    };
    trace.abi.writeStringVariable = [this](std::string variableName,
                                           std::string value) {
        writeStringVariable(std::move(variableName), std::move(value));
    };
    trace.abi.readGuestByte = [this](std::uint16_t address) {
        return guestMemory_.read8(address);
    };
    trace.abi.writeGuestByte = [this](std::uint16_t address, std::uint8_t byte) {
        guestMemory_.write8(address, byte);
    };
    trace.abi.refreshGuestStringMirror = [this](std::uint16_t address) {
        const auto location = sourceStringLocation(address);
        if (!location) return;
        const auto base = variables_.find(location->first);
        if (base == variables_.end()) return;
        const auto start = static_cast<PmGuestAddress>(
            guestWordBits(base->second));
        if (guestMemory_.containsCStringBuffer(start))
            stringVariables_[location->first] = guestMemory_.readCStringBuffer(start);
    };
    trace.abi.readGuestString = [this](std::uint16_t address) {
        return readSourceGuestString(address);
    };
    trace.abi.writeGuestString = [this](std::uint16_t address,
                                        std::string value) {
        writeSourceGuestString(address, std::move(value));
    };
    trace.abi.setStringPointer = [this](std::string variableName,
                                        std::string base, std::int32_t offset) {
        setStringPointer(std::move(variableName), std::move(base), offset);
    };
    if (sourcePc98) {
        trace.argumentExpressions = trace.abi.argumentExpressions;
    } else {
        trace.abi.stringArguments.clear();
        trace.abi.argumentExpressions.clear();
        trace.abi.yield = false;
        trace.abi.yieldReason.clear();
        trace.abi.repeatOnYield = false;
        for (const auto& argument : arguments) {
            const auto expression = join(argument);
            trace.argumentExpressions.push_back(expression);
            trace.abi.argumentExpressions.push_back(expression);
            if (isStringExpression(argument)) {
                trace.abi.stringArguments.push_back(evaluateString(argument));
            } else if (trace.argumentExpressions.size() <= 8U) {
                const auto registerIndex = trace.argumentExpressions.size() - 1U;
                trace.abi.setRegister(registerIndex, evaluate(argument));
            }
        }
    }
    return trace;
}

void PmBasicRuntime::bindLocalArguments(
    const std::vector<std::vector<PmToken>>& arguments) {
    if (platform_ == ScriptPlatform::Pc98Japanese) {
        bindSourceArguments(arguments);
        return;
    }
    static constexpr std::array<const char*, 8> registerNames{
        "AX", "BX", "CX", "DX", "SI", "DI", "BP", "ES",
    };
    abiState_.stringArguments.clear();
    abiState_.argumentExpressions.clear();
    bool boundStringRegister = false;
    for (std::size_t index = 0; index < arguments.size(); ++index) {
        const auto& argument = arguments[index];
        abiState_.argumentExpressions.push_back(join(argument));
        if (isStringExpression(argument)) {
            const auto value = evaluateString(argument);
            abiState_.stringArguments.push_back(value);
            // Local PM-BASIC procedures receive each argument in its
            // positional register. String parameters are far pointers, so
            // keep the backing buffer alive and bind that register to it.
            // Several source helpers also consume their first string through
            // SI (for example LOADXX), so retain that shared-register view.
            const auto buffer = "__PM2_ARG" + std::to_string(index);
            setStringVariable(buffer, value);
            if (index < registerNames.size()) {
                setStringPointer(registerNames[index], buffer, 0);
            }
            if (!boundStringRegister) {
                setStringPointer("SI", buffer, 0);
                boundStringRegister = true;
            }
        } else if (index < 8) {
            abiState_.setRegister(index, evaluate(argument));
        }
    }
    syncAbiVariables();
}

void PmBasicRuntime::executeSourceDeclaration(const PmStatement& statement) {
    // Preserve token boundaries lost by join(): BBCMDGNM does not skip
    // whitespace between a sign and its digits, or within a symbol.
    std::string raw;
    std::size_t end = statement.tokens.front().column;
    for (const auto& token : statement.tokens) {
        if (token.column > end) raw.append(token.column - end, ' ');
        raw += token.lexeme;
        end = token.column + token.lexeme.size();
    }
    asm98::DefinitionScan scan(raw, &guestMemory_);
    if (!scan.take('.')) return;
    scan.blanks();
    const auto name = scan.declarationSymbol();
    scan.blanks();
    // A zero-length record terminates the original segmented symbol table.
    // The host registry cannot represent that corruption; fail closed.
    if (name.empty()) { setVariable("FLAGERROR", 112); return; }
    const auto lookup = [this](const std::string& key) {
        if (guestMemory_.containsSymbol(key)) {
            const auto address = guestMemory_.resolveWord(key);
            guestMemory_.write16(kPc98SourceSymbolOffsetWord, address);
            guestMemory_.write16(kPc98SourceSymbolSegmentWord, kPc98VirtualDataSelector);
            return guestMemory_.read16(address);
        }
        return guestWordBits(variable(key));
    };
    const bool array = scan.take('[');
    std::uint16_t count = 1;
    if (array) {
        scan.blanks();
        count = scan.value(lookup);
        scan.blanks();
        // BBDEFINE_DIM does not require the closing bracket.
        scan.take(']');
    } else if (scan.peek() != '=' && scan.peek() != '\0') {
        setVariable("FLAGERROR", 112);
        return;
    }
    const bool first = !guestMemory_.containsSymbol(name);
    if (!array && first && (variables_.contains(name) || stringVariables_.contains(name))) {
        // Preserve the prior host-seeded compatibility path.
        localSymbols_.insert(name);
        return;
    }
    const auto cell = registerSourceLocalWords(name, count);
    if (!cell) return;
    if (first && array) {
        for (std::uint16_t index = 0; index < count; ++index) {
            const auto key = name + '[' + std::to_string(index) + ']';
            localSymbols_.insert(key);
            setVariable(key, 0);
        }
    }
    if (first && !array) setVariable(name, 0);
    scan.blanks();
    if (!scan.take('=')) return;
    std::size_t index = 0;
    do {
        scan.blanks();
        const auto destination = static_cast<std::size_t>(*cell) + index * 2U;
        if (destination + 2U > kPc98UserAreaAddress + kPc98UserAreaCapacity)
            throw Error("PC-98 definition initializer exceeds virtual USER_AREA");
        const auto at = static_cast<PmGuestAddress>(destination);
        const auto key = array ? name + '[' + std::to_string(index) + ']' : name;
        const bool visible = first && index < count;
        if (scan.quoted()) {
            auto value = scan.literal();
            const auto address = allocateSourceDefinitionString(value);
            guestMemory_.write16(at, address);
            if (visible) {
                guestMemory_.registerCStringPointers(name);
                setNumericValue(key, address);
                stringVariables_[key] = address == kPc98DummyStringAddress ? std::string{} : std::move(value);
            }
        } else {
            const auto value = scan.value(lookup);
            guestMemory_.write16(at, value);
            if (visible) setVariable(key, signedGuestWord(value));
        }
        ++index;
        scan.blanks();
    } while (scan.take(','));
    // Any other suffix remains for LINEALZE in the original; this token IR
    // has no raw continuation cursor. Do not reinterpret it as arithmetic.
}

void PmBasicRuntime::executeDeclaration(const PmStatement& statement) {
    if (platform_ == ScriptPlatform::Pc98Japanese) {
        if (!statement.tokens.empty()) executeSourceDeclaration(statement);
        return;
    }
    if (statement.name.empty()) return;
    const auto localName = normalize(statement.name);
    const auto assignment = assignmentAt(statement.tokens);
    const auto arrayOpen = statement.tokens.size() > 2U &&
                                   statement.tokens[2].kind == PmTokenKind::LeftBracket
                               ? 2U : statement.tokens.size();
    if (arrayOpen < assignment) {
        std::size_t depth = 1;
        std::size_t arrayClose = arrayOpen + 1U;
        for (; arrayClose < assignment; ++arrayClose) {
            if (statement.tokens[arrayClose].kind == PmTokenKind::LeftBracket) ++depth;
            else if (statement.tokens[arrayClose].kind == PmTokenKind::RightBracket && depth > 0U && --depth == 0U) break;
        }
        if (arrayClose < assignment) {
            const std::vector<PmToken> dimension(statement.tokens.begin() + arrayOpen + 1U,
                                                statement.tokens.begin() + arrayClose);
            const auto elementCount = evaluate(dimension);
            if (elementCount > 0) {
                const auto values = statement.expression.empty() ? std::vector<std::vector<PmToken>>{} : splitCommaExpressions(statement.expression);
                const auto count = std::min<std::size_t>(static_cast<std::size_t>(elementCount), values.size());
                for (std::size_t index = 0; index < count; ++index) {
                    const auto key = localName + '[' + std::to_string(index) + ']';
                    if (isStringExpression(values[index])) setStringVariable(key, evaluateString(values[index]));
                    else setVariable(key, evaluate(values[index]));
                }
                return;
            }
        }
    }
    if (!variables_.contains(localName) && !stringVariables_.contains(localName)) {
        if (isStringExpression(statement.expression)) setStringVariable(localName, evaluateString(statement.expression));
        else setVariable(localName, statement.expression.empty() ? 0 : evaluate(statement.expression));
    }
}

// BBCOMPIL SYMBOLGET differs from BBSYMBGET in that it does not clear
// STRSYMLEN before BBSTRSYMBGET. Reuse the byte scanner, but do not run it
// during evaluation: a compiled physical line is reused by BBCOMPLIN.
namespace {
using ScanTokens = std::vector<PmToken>;
void scanCompilerSymbols(const ScanTokens& tokens, PmBasicGuestMemory& memory,
                         bool condition = false) {
    if (tokens.empty()) return;
    using K = PmTokenKind;
    const auto& first = tokens.front();
    if (!condition && first.kind != K::Identifier) return;
    // Host-only generated commands have no original SYMBOLGET call.
    if (!condition && first.lexeme.starts_with("__PM2_")) return;
    bool operand = true;
    for (std::size_t i = 0; i < tokens.size(); ++i) {
        const auto& t = tokens[i];
        if (t.kind == K::LeftBracket) {
            // BBSTRDIM_GET uses BBVALUE_GET, not SYMBOLGET, for the index.
            std::string index;
            auto end = t.column + 1;
            std::size_t j = i + 1;
            for (; j < tokens.size() && tokens[j].kind != K::RightBracket; ++j) {
                if (tokens[j].column > end) index.append(tokens[j].column - end, ' ');
                index += tokens[j].lexeme;
                end = tokens[j].column + tokens[j].lexeme.size();
            }
            if (j == tokens.size()) return; // malformed dimension not modeled
            if (j != i + 1) {
                asm98::DefinitionScan scan(index, &memory);
                scan.blanks();
                scan.value([](const std::string&) -> std::uint16_t { return 0; });
            }
            i = j;
            operand = false;
            continue;
        }
        if (t.kind == K::String) { operand = false; continue; }
        if (t.kind == K::Text || t.kind == K::At || t.kind == K::Dot) return;
        std::string text;
        if (operand && t.kind == K::Operator && (t.lexeme == "+" || t.lexeme == "-")) {
            text = t.lexeme;
            if (i + 1 < tokens.size() && tokens[i+1].column == t.column + 1 &&
                (tokens[i+1].kind == K::Identifier || tokens[i+1].kind == K::Integer)) {
                text += tokens[++i].lexeme;
            }
        } else if (t.kind == K::Identifier || t.kind == K::Integer) {
            text = t.lexeme;
        } else {
            operand = t.kind != K::RightParen && t.kind != K::RightBracket;
            continue;
        }
        asm98::DefinitionScan scan(text, &memory);
        scan.symbol(false);
        operand = false;
        // Command keywords consume a following symbol as a fresh operand.
        if (i == 0 && (text == "GOTO" || text == "LOOP")) operand = true;
    }
    // CALC_CONVERT_5 performs an empty SYMBOLGET for a missing operand.
    if (!condition && tokens.back().kind == K::Operator &&
        (tokens.back().lexeme == "=" || tokens.back().lexeme == "+=" ||
         tokens.back().lexeme == "-=" || tokens.back().lexeme == "*=" ||
         tokens.back().lexeme == "/=")) {
        asm98::DefinitionScan empty("", &memory);
        empty.symbol(false);
    }
}

// BBJP_TABLESCH returns a physical text offset, not an IR label index.
// Raw-less host fixtures retain their historical map; do not pretend their
// synthesized diagnostic table has the same append offsets as the IR.
struct ResolvedTextTarget {
    std::size_t instruction;
    std::optional<std::uint16_t> address;
};
std::optional<ResolvedTextTarget> mapTextAddress(const PmScript& script,
        const PmBasicGuestMemory& memory, std::uint16_t address, const std::string& name) {
    const auto start = memory.read16(kPc98TextStartWord);
    if (address < start) throw Error("PC-98 label address precedes TEXT_TOP");
    const auto offset = static_cast<std::size_t>(address - start);
    for (std::size_t i = 0; i < script.statements.size(); ++i) {
        const auto& candidate = script.statements[i];
        if (candidate.sourceLineOffset && *candidate.sourceLineOffset == offset)
            return ResolvedTextTarget{i + (candidate.kind == PmStatementKind::Label ? 1U : 0U), address};
    }
    throw Error("PC-98 text target does not map to an IR line start: " + name);
}
std::optional<std::uint16_t> lookupTextAddress(const PmBasicGuestMemory& memory,
                                               const std::string& name) {
    const auto maximum = memory.read16(kPc98StrSymbolMaximumWord);
    asm98::DefinitionScan scan(std::string_view(name).substr(0, maximum));
    const auto symbol = scan.symbol();
    const auto hit = asm98::lookupJumpTable(memory, symbol);
    return hit ? std::optional<std::uint16_t>(hit->address) : std::nullopt;
}
std::optional<ResolvedTextTarget> resolveTextTarget(const PmScript& script,
        const PmBasicGuestMemory& memory, const std::string& name) {
    if (script.platform != ScriptPlatform::Pc98Japanese || !script.rawSource) {
        const auto it = script.labels.find(name);
        if (it == script.labels.end()) return std::nullopt;
        return ResolvedTextTarget{it->second + 1, std::nullopt};
    }
    const auto address = lookupTextAddress(memory, name);
    return address ? mapTextAddress(script, memory, *address, name) : std::nullopt;
}
std::string sourceLineKey(const PmStatement& statement) {
    return normalize(statement.location.script) + ":" + std::to_string(statement.location.line);
}
std::string compiledTargetKey(const PmStatement& statement, const std::string& name) {
    return sourceLineKey(statement) + ":" + normalize(name);
}

// BBJPGET scans decoded bytes, not the parser's normalized label map.
// For host-only merged fixtures, the original append offsets are unknown;
// synthesize CRLF lines for diagnostics without changing the IR jump path.
void scanSourceLabels(const PmScript& script, PmBasicGuestMemory& memory) {
    if (script.rawSource) {
        asm98::buildJumpTable(memory, *script.rawSource);
        return;
    }
    std::vector<std::uint8_t> raw;
    std::optional<std::pair<std::string, std::size_t>> previous;
    for (const auto& statement : script.statements) {
        auto key = std::make_pair(statement.location.script, statement.location.line);
        if (previous && *previous == key) continue;
        previous = std::move(key);
        raw.insert(raw.end(), statement.raw.begin(), statement.raw.end());
        raw.push_back('\r'); raw.push_back('\n');
    }
    asm98::buildJumpTable(memory, raw);
}
} // namespace

void PmBasicRuntime::prepareSourceLine(const PmScript& script,
                                      const PmStatement& current) {
    if (platform_ != ScriptPlatform::Pc98Japanese) return;
    const auto key = std::make_pair(normalize(current.location.script),
                                    current.location.line);
    // BBCOMPLIN tests TAG_NOTCOM before running LINEGET/LINEALZE again.
    if (notCompiledSourceLines_.contains(sourceLineKey(current)))
        throw SourceCompileFailure("BBCOMPLIN: cached TAG_NOTCOM (AX=1)");
    if (preparedSourceLines_.contains(key)) return;
    const auto fail = [&](unsigned code, const std::string& detail) {
        setVariable("FLAGERROR", code);
        throw SourceCompileFailure("BBERROR " + std::to_string(code) + ": " + detail);
    };
    // LINEGET is a first-compile side effect, not a repeated execution step.
    // Limit the virtual source view to the known physical line; raw LF-only
    // fixtures and EOF without CR are bounded host adapters.
    bool scratchReady = false;
    std::string_view rawLine;
    if (script.rawSource && current.sourceLineOffset &&
        *current.sourceLineOffset <= script.rawSource->size()) {
        const auto offset = *current.sourceLineOffset;
        const auto count = std::min(current.raw.size(), script.rawSource->size()-offset);
        const auto view = std::span<const std::uint8_t>(*script.rawSource).subspan(offset,count);
        rawLine = std::string_view(current.raw).substr(0,count);
        scratchReady = asm98::beginCompileLine(guestMemory_,view,
            static_cast<std::uint16_t>(guestMemory_.read16(kPc98TextStartWord)+offset));
    }
    const auto knownSymbol = [&](const std::string& name) {
        // Registered host-only test/native extensions and exposed guest DATA
        // retain compatibility. A known retail symbol need not be implemented.
        const auto symbol = normalize(name);
        return asm98::hasSourceSymbol(symbol) || guestMemory_.containsSymbol(symbol) ||
            symbol.starts_with("__PM2_") || (nativeApi_ && nativeApi_->hasFunction(symbol));
    };
    const auto checkAssignment = [&](const ScanTokens& tokens) {
        if (tokens.empty() || tokens.front().kind != PmTokenKind::Identifier) return;
        const auto at = assignmentAt(tokens);
        if (at == tokens.size() || !knownSymbol(tokens.front().lexeme)) return;
        const auto& op = tokens[at].lexeme;
        if (at + 1 == tokens.size() && op != "++" && op != "--")
            fail(107, "missing assignment operand");
    };

    const auto checkCallDelimiters = [&](const ScanTokens& tokens) {
        if (tokens.size() < 2 || tokens[1].kind != PmTokenKind::LeftParen) return;
        unsigned depth = 0;
        for (auto it = tokens.begin() + 1; it != tokens.end(); ++it) {
            if (it->kind == PmTokenKind::LeftParen) ++depth;
            if (it->kind == PmTokenKind::RightParen && --depth == 0) return;
        }
        // STK_CALL_SET bounds-checks the physical line while looking for ')'.
        // A failed physical line must not run even its first valid command.
        fail(107, "unterminated CALL operand list");
    };

    const auto compileTarget = [&](const PmStatement& candidate, const std::string& name,
                                   bool isGoto) {
        if (!script.rawSource) return;
        const auto address = lookupTextAddress(guestMemory_, name);
        if (!address && isGoto) fail(107, "unknown GOTO label: " + name);
        if (!address && !isGoto && !knownSymbol(name))
            fail(116, "compile symbol undefined: " + name);
        compiledTextTargets_.insert_or_assign(compiledTargetKey(candidate, name),
            address ? static_cast<std::int32_t>(*address) : -1);
    };
    for (const auto& candidate : script.statements) {
        if (!sameName(candidate.location.script, current.location.script) ||
            candidate.location.line != current.location.line) {
            continue;
        }
        if (candidate.kind == PmStatementKind::Declaration) {
            executeDeclaration(candidate);
            continue;
        }
        if (candidate.kind == PmStatementKind::Unknown)
            throw SourceCompileFailure("BBCOMPLIN: line was not compiled (TAG_NOTCOM, AX=1)");
        if (candidate.kind != PmStatementKind::If) {
            if (candidate.kind == PmStatementKind::Assignment ||
                candidate.kind == PmStatementKind::Call ||
                candidate.kind == PmStatementKind::Goto ||
                candidate.kind == PmStatementKind::Load ||
                candidate.kind == PmStatementKind::Loop ||
                candidate.kind == PmStatementKind::Return) {
                scanCompilerSymbols(candidate.tokens, guestMemory_);
                if (candidate.kind == PmStatementKind::Assignment) checkAssignment(candidate.tokens);
                if (candidate.kind == PmStatementKind::Call || candidate.kind == PmStatementKind::Load)
                    checkCallDelimiters(candidate.tokens);
                if (candidate.kind == PmStatementKind::Goto || candidate.kind == PmStatementKind::Call)
                    compileTarget(candidate, candidate.name, candidate.kind == PmStatementKind::Goto);
            }
            continue;
        }
        // LINEALZE compiles the entire IF line, even if the predicate will
        // be false; scan operands and supported inline commands in order.
        if (!candidate.tokens.empty() && candidate.tokens.front().lexeme == "IF") {
            asm98::DefinitionScan command("IF", &guestMemory_);
            command.symbol(false);
        }
        scanCompilerSymbols(candidate.condition, guestMemory_, true);
        for (const auto& body : splitInlineCommands(candidate.inlineBody)) {
            if (body.empty() || body.front().kind != PmTokenKind::Dot ||
                body.size() < 2U) {
                scanCompilerSymbols(body, guestMemory_);
                checkAssignment(body);
                if (!body.empty() && body.front().kind == PmTokenKind::Identifier) {
                    const auto& name = body.front().lexeme;
                    if (assignmentAt(body) == body.size())
                        checkCallDelimiters(body);
                    if (name == "GOTO")
                        compileTarget(candidate, body.size() > 1 ? body[1].lexeme : std::string{}, true);
                    else if (name != "LOAD" && name != "END" && name != "RET" &&
                             name != "RETURN" && name != "LOOP" && assignmentAt(body) == body.size())
                        compileTarget(candidate, name, false);
                }
                continue;
            }
            PmStatement declaration;
            declaration.kind = PmStatementKind::Declaration;
            declaration.location = candidate.location;
            declaration.raw = candidate.raw;
            declaration.tokens = body;
            declaration.name = body[1].lexeme;
            const auto assignment = assignmentAt(body);
            if (assignment < body.size()) {
                declaration.expression.assign(
                    body.begin() + static_cast<std::ptrdiff_t>(assignment + 1U),
                    body.end());
            }
            executeDeclaration(declaration);
        }
    }
    // Exact LINEALZE subset: single RET/GOTO/bare text call and scalar
    // numeric/WORD calculation. Other syntax remains IR-only.
    if (scratchReady && rawLine.size() < guestMemory_.read16(kPc98CompileSizeWord)) {
        const auto tabs = rawLine.find_first_not_of('\t');
        const auto prefix = tabs == std::string_view::npos ? rawLine.size() : tabs;
        auto body = rawLine.substr(prefix);
        while (!body.empty() && body.front()==' ') body.remove_prefix(1);
        while (!body.empty() && body.back()==' ') body.remove_suffix(1);
        std::vector<std::uint8_t> binary(prefix, '\t');
        bool exact = false;
        if (current.kind == PmStatementKind::Return && body == "RET") {
            binary.push_back(0x15); exact=true;
        } else if (current.kind == PmStatementKind::Goto || current.kind == PmStatementKind::Call) {
            const bool jump = current.kind == PmStatementKind::Goto;
            const auto expected = jump ? "GOTO " + current.name : current.name;
            const auto it = compiledTextTargets_.find(compiledTargetKey(current,current.name));
            if (body == expected && it != compiledTextTargets_.end() && it->second >= 0) {
                const auto address = static_cast<std::uint16_t>(it->second);
                binary.push_back(jump ? 0x14 : 0x13);
                binary.push_back(static_cast<std::uint8_t>(address));
                binary.push_back(static_cast<std::uint8_t>(address >> 8));
                exact=true;
            }
        }
        if (current.kind == PmStatementKind::Assignment &&
            guestMemory_.read16(kPc98StrSymbolMaximumWord)==32 &&
            !current.tokens.empty() && !lookupTextAddress(guestMemory_,current.tokens.front().lexeme)) {
            const auto resolveData = [&](std::string_view name) -> std::optional<std::uint16_t> {
                const auto* record = asm98::findSourceSymbol(name);
                if (record && record->segment != asm98::SourceSegment::Data) return std::nullopt;
                if (!record && !localSymbols_.contains(std::string(name))) return std::nullopt;
                if (!guestMemory_.containsSymbol(name)) return std::nullopt;
                try { return guestMemory_.resolveWord(name); }
                catch (const std::out_of_range&) { return std::nullopt; }
            };
            const auto scalar=asm98::encodeScalarLine(body,resolveData);
            if (scalar.status==asm98::ScalarEncoding::Status::CodeOperand)
                fail(107,"CALC_CONVERT operand is a CODE/CODE01 symbol");
            if (scalar.status==asm98::ScalarEncoding::Status::Complete) {
                if (scalar.symbolOffset) {
                    guestMemory_.write16(kPc98SymbolOffsetWord, *scalar.symbolOffset);
                    guestMemory_.write16(kPc98SymbolSegmentWord, kPc98VirtualDataSelector);
                }
                if (scalar.sourceSymbolOffset) {
                    guestMemory_.write16(kPc98SourceSymbolOffsetWord, *scalar.sourceSymbolOffset);
                    guestMemory_.write16(kPc98SourceSymbolSegmentWord, kPc98VirtualDataSelector);
                }
                const auto dimensionOffset = scalar.dimensionIndexAddress
                    ? static_cast<std::uint16_t>(guestMemory_.read16(
                        *scalar.dimensionIndexAddress) * 2U)
                    : scalar.dimensionByteOffset;
                guestMemory_.write16(kPc98DimensionOffsetWord, dimensionOffset);
                binary.insert(binary.end(),scalar.bytes.begin(),scalar.bytes.end());
                exact=true;
            }
        }
        if (exact && !asm98::finishCompileLine(guestMemory_,binary,rawLine.size())) {
            guestMemory_.write16(kPc98TextPointersWordAddress+2,guestMemory_.read16(kPc98CompileNowTextWord));
            fail(124,"compiled bytes exceed original line length");
        }
    }
    preparedSourceLines_.insert(key);
}

std::vector<std::string> PmBasicRuntime::resolveLoadTargets(
    const std::vector<std::vector<PmToken>>& arguments) {
    // BBC_LOAD (BBCTOOL.ASM) consumes REG_SI after normal STK_CALL_SET
    // binding, even when LOAD has no explicit operands. BBTEXT SLCKANI
    // supports one or two comma-separated names in that single C string.
    if (platform_ == ScriptPlatform::Pc98Japanese) {
        bindSourceArguments(arguments);
        auto cursor = guestWordBits(variable("SI"));
        std::vector<std::string> targets;
        for (int slot = 0; slot < 2; ++slot) {
            auto end = cursor;
            bool nextSlot = false;
            // BBTEXT SLCKANI counts an empty slot too, scans up to 160
            // bytes per slot, and limits NAMETBL to two entries.
            for (int n = 0; n < 160; ++n) {
                const auto byte = guestMemory_.read8(end++);
                if (byte == ',') {
                    nextSlot = true;
                    break;
                }
                if (byte == 0) break;
            }
            // TXT_FLNSET separately copies at most PATH_STRING_LEN bytes.
            // A separator or any control byte ends the copied filename.
            std::string name;
            for (int n = 0; n < 32; ++n) {
                const auto byte = guestMemory_.read8(cursor++);
                if (byte < ' ' || byte == ',') break;
                name.push_back(static_cast<char>(byte));
            }
            if (name.empty()) throw Error("PC-98 LOAD has an empty REG_SI filename slot");
            if (name.find('.') == std::string::npos) name += ".TXT";
            targets.push_back(normalize(std::move(name)));
            if (!nextSlot) break;
            cursor = end;
        }
        return targets;
    }
    std::vector<std::string> values;
    if (arguments.empty()) {
        const auto value = stringVariable("SI");
        if (!value.empty()) {
            values.push_back(value);
        }
        return loadNames(values);
    }
    for (const auto& argument : arguments) {
        if (isStringExpression(argument)) {
            values.push_back(evaluateString(argument));
        }
    }
    return loadNames(values);
}

RuntimeResult PmBasicRuntime::runInternal(const PmScript& script,
                                          std::size_t maxSteps,
                                          bool stopOnNative,
                                          RuntimeContext* persistentContext) {
    activatePlatform(script.platform);
    RuntimeResult result;
    RuntimeContext localContext;
    auto* context = persistentContext != nullptr ? persistentContext : &localContext;
    if (!context->active || normalize(context->scriptName) != normalize(script.name)) {
        if (script.platform == ScriptPlatform::Pc98Japanese)
            scanSourceLabels(script, guestMemory_);
        context->scriptName = script.name;
        context->instruction = 0;
        context->inlineCommand = 0;
        context->returnStack.clear();
        context->returnInlineStack.clear();
        if (script.platform == ScriptPlatform::Pc98Japanese)
            guestMemory_.write16(kPc98TextStackCursorWord, 0);
        context->pendingSourceCall = {};
        context->active = true;
    }
    auto& instruction = context->instruction;
    auto& returnStack = context->returnStack;
    const auto enterTextTarget = [&](const ResolvedTextTarget& target) {
        if (target.address) guestMemory_.write16(kPc98TextPointersWordAddress + 2, *target.address);
        instruction = target.instruction;
        context->inlineCommand = 0;
    };
    const auto cachedTarget = [&](const PmStatement& statement, const std::string& name) {
        if (script.platform != ScriptPlatform::Pc98Japanese || !script.rawSource)
            return resolveTextTarget(script, guestMemory_, name);
        const auto key = compiledTargetKey(statement, name);
        auto hit = compiledTextTargets_.find(key);
        // Resolve a source call target at its first compilation.
        if (hit == compiledTextTargets_.end()) {
            const auto address = lookupTextAddress(guestMemory_, name);
            hit = compiledTextTargets_.emplace(key, address ? static_cast<std::int32_t>(*address) : -1).first;
        }
        if (hit->second < 0) return std::optional<ResolvedTextTarget>{};
        return mapTextAddress(script, guestMemory_, static_cast<std::uint16_t>(hit->second), name);
    };
    const auto gotoTarget = [&](const PmStatement& statement, const std::string& name) {
        const auto target = cachedTarget(statement, name);
        if (!target && script.platform == ScriptPlatform::Pc98Japanese && script.rawSource) {
            setVariable("FLAGERROR", 107);
            throw SourceCompileFailure("BBERROR 107: unknown GOTO label: " + name);
        }
        return target;
    };
    // IR projection only: compiled continuation byte positions are not yet
    // materialized. Same-line continuation uses the physical line start.
    const auto returnTextAddress = [&](std::size_t pc) -> std::uint16_t {
        if (pc < script.statements.size() && script.statements[pc].sourceLineOffset)
            return static_cast<std::uint16_t>(guestMemory_.read16(kPc98TextStartWord) +
                *script.statements[pc].sourceLineOffset);
        if (script.rawSource && pc == script.statements.size())
            return static_cast<std::uint16_t>(guestMemory_.read16(kPc98TextStartWord) + script.rawSource->size());
        return 0;
    };
    const auto pushReturn = [&](std::size_t pc, std::size_t inlineIndex) {
        if (returnStack.size() != context->returnInlineStack.size())
            throw Error("PM-BASIC return stack is inconsistent");
        if (platform_ == ScriptPlatform::Pc98Japanese) {
            const auto cursor = guestMemory_.read16(kPc98TextStackCursorWord);
            const auto maximum = guestMemory_.read16(kPc98TextStackMaximumWord);
            if (cursor >= maximum || cursor >= 2U*kPc98TextStackStorageWords ||
                cursor != 2U*returnStack.size()) {
                setVariable("FLAGERROR", 117);
                throw Error("PC-98 text stack overflow or inconsistent cursor (BBERROR 117)");
            }
            guestMemory_.write16(kPc98TextStackAddress + cursor, returnTextAddress(pc));
            guestMemory_.write16(kPc98TextStackCursorWord, cursor + 2U);
        }
        returnStack.push_back(pc);
        context->returnInlineStack.push_back(inlineIndex);
    };
    const auto popReturn = [&]() {
        if (platform_ == ScriptPlatform::Pc98Japanese) {
            const auto cursor = guestMemory_.read16(kPc98TextStackCursorWord);
            if (cursor < 2U || cursor > 2U*kPc98TextStackStorageWords || cursor != 2U*returnStack.size()) {
                setVariable("FLAGERROR", 117);
                throw Error("PC-98 text stack underflow or inconsistent cursor (BBERROR 117)");
            }
            guestMemory_.write16(kPc98TextStackCursorWord, cursor - 2U);
            const auto address = guestMemory_.read16(kPc98TextStackAddress + cursor - 2U);
            guestMemory_.write16(kPc98TextPointersWordAddress + 2U, address);
            // The compiled byte offset is not yet available; do not silently
            // redirect an inline IR continuation through an arbitrary WORD.
            if (script.rawSource && address != returnTextAddress(returnStack.back()))
                throw Error("PC-98 mutated text return address cannot map to compiled IR continuation");
        }
        instruction = returnStack.back();
        returnStack.pop_back();
        context->inlineCommand = context->returnInlineStack.back();
        context->returnInlineStack.pop_back();
    };
    const auto clearTemporaryLocalStringRegisters = [this]() {
        if (platform_ == ScriptPlatform::Pc98Japanese) return;
        // Positional string arguments are backed by __PM2_ARG buffers while
        // a local label runs. AX/BX/CX/DX and DI/BP/ES are caller-clobbered;
        // remove only those temporary pointer views on local return or LOAD
        // so a later numeric native result (including zero) is not mistaken
        // for the same string pointer. SI keeps its established source use as
        // the string stack/output register.
        static constexpr std::array<const char*, 7> callerClobbered{
            "AX", "BX", "CX", "DX", "DI", "BP", "ES",
        };
        for (const auto* name : callerClobbered) {
            const auto pointer = stringPointers_.find(name);
            if (pointer != stringPointers_.end() &&
                pointer->second.base.starts_with("__PM2_ARG")) {
                setVariable(name, variable(name));
            }
        }
    };
    const auto deactivate = [&]() {
        if (persistentContext != nullptr) {
            context->active = false;
        }
    };
    const auto traceVm = [&](std::string_view event, const PmStatement& statement,
                             std::string detail = {}) {
        if (!vmTraceEnabled()) {
            return;
        }
        std::cerr << "vm " << event << ' ' << statement.location.script << ':'
                  << statement.location.line << " pc=" << instruction
                  << " inline=" << context->inlineCommand
                  << " ret=" << returnStack.size()
                  << " schline=" << variable("SCHD_LINE")
                  << " schcount=" << variable("SCH_COUNT")
                  << " islct=" << variable("ISLCT")
                  << " iworks=" << variable("I_WORKS")
                  << " isitm=" << variable("ISITM");
        if (!detail.empty()) {
            std::cerr << ' ' << detail;
        }
        std::cerr << '\n';
    };
    const auto pendingSourceCallMatches = [&](
        const std::string& name, const PmSourceLocation& location,
        bool inlineCommand, std::size_t inlineCommandIndex) {
        const auto& pending = context->pendingSourceCall;
        return pending.active && normalize(pending.name) == normalize(name) &&
               normalize(pending.location.script) == normalize(location.script) &&
               pending.location.line == location.line &&
               pending.location.column == location.column &&
               pending.inlineCommand == inlineCommand &&
               pending.inlineCommandIndex == inlineCommandIndex;
    };
    const auto makeResumableSourceCall = [&](
        const std::string& name,
        const std::vector<std::vector<PmToken>>& arguments,
        const PmSourceLocation& location, bool inlineCommand,
        std::size_t inlineCommandIndex) {
        const bool retrying = platform_ == ScriptPlatform::Pc98Japanese &&
            pendingSourceCallMatches(name, location, inlineCommand,
                                     inlineCommandIndex);
        if (context->pendingSourceCall.active && !retrying) {
            context->pendingSourceCall = {};
        }
        auto trace = makeNativeCall(name, arguments, location, !retrying);
        trace.abi.retryingPendingCall = retrying;
        if (retrying) {
            const auto& pending = context->pendingSourceCall;
            for (std::size_t index = 0; index < pending.inputRegisters.size(); ++index) {
                trace.abi.setRegister(index, pending.inputRegisters[index]);
                setNumericValue(sourceRegisterNames[index], pending.inputRegisters[index]);
            }
            trace.abi.stringArguments = pending.stringArguments;
            trace.abi.argumentExpressions = pending.argumentExpressions;
            trace.argumentExpressions = pending.argumentExpressions;
            trace.abi.yield = false;
            trace.abi.yieldReason.clear();
            trace.abi.repeatOnYield = false;
        }
        return std::pair<NativeCallTrace, bool>{std::move(trace), retrying};
    };
    const auto invokeResumableSourceCall = [&](
        NativeCallTrace& trace, bool retrying, bool inlineCommand,
        std::size_t inlineCommandIndex) {
        const auto inputRegisters = trace.abi.registers();
        const auto inputStringArguments = trace.abi.stringArguments;
        const auto inputArgumentExpressions = trace.argumentExpressions;
        const auto invoked = nativeApi_ != nullptr &&
                             nativeApi_->invoke(trace.name, trace.abi);
        if (!stopOnNative && !invoked) {
            throw Error("unimplemented PM-BASIC native: " + trace.name);
        }
        if (!invoked) return false;

        // Source registers are memory cells, not real CPU registers. Native
        // translations can return through the ABI fields, a named WORD, or
        // direct DS bytes. Preserve memory-only changes when a field was
        // untouched; explicit field results retain their existing precedence.
        if (platform_ == ScriptPlatform::Pc98Japanese) {
            const auto outputRegisters = trace.abi.registers();
            for (std::size_t i = 0; i < sourceRegisterNames.size(); ++i) {
                const auto memoryValue = variable(sourceRegisterNames[i]);
                if (guestWordBits(outputRegisters[i]) == guestWordBits(inputRegisters[i]) &&
                    guestWordBits(memoryValue) != guestWordBits(inputRegisters[i]))
                    trace.abi.setRegister(i, memoryValue);
            }
        }
        const bool remainsPending = persistentContext != nullptr &&
            platform_ == ScriptPlatform::Pc98Japanese && trace.abi.yield &&
            trace.abi.repeatOnYield;
        if (remainsPending) {
            if (!retrying) {
                PmBasicPendingSourceCall pending;
                pending.active = true;
                pending.name = trace.name;
                pending.location = trace.location;
                pending.inlineCommand = inlineCommand;
                pending.inlineCommandIndex = inlineCommandIndex;
                pending.inputRegisters = inputRegisters;
                pending.stringArguments = inputStringArguments;
                pending.argumentExpressions = inputArgumentExpressions;
                context->pendingSourceCall = std::move(pending);
            }
            // A yielding wrapper may have written output registers, but the
            // guest CALL has not returned yet. Keep its original input state
            // visible until the native completes; named variable writes made
            // through the ABI callbacks remain immediate.
            const auto& pending = context->pendingSourceCall;
            for (std::size_t index = 0; index < pending.inputRegisters.size(); ++index) {
                trace.abi.setRegister(index, pending.inputRegisters[index]);
                setNumericValue(sourceRegisterNames[index], pending.inputRegisters[index]);
            }
            trace.abi.stringArguments = pending.stringArguments;
            trace.abi.argumentExpressions = pending.argumentExpressions;
            trace.argumentExpressions = pending.argumentExpressions;
        } else {
            abiState_ = trace.abi;
            syncAbiVariables();
            context->pendingSourceCall = {};
        }
        return true;
    };
    const auto makeResumableStringCall = [&](const std::string& name,
                                              std::string value,
                                              const PmSourceLocation& location,
                                              std::size_t partIndex) {
        auto [trace, retrying] = makeResumableSourceCall(name, {}, location, true, partIndex);
        trace.abi.callOrigin = PmBasicAbiCallOrigin::HostGenerated;
        if (!retrying) {
            trace.argumentExpressions = {"<KOSOTEXT>"};
            trace.abi.argumentExpressions = trace.argumentExpressions;
            trace.abi.stringArguments = {std::move(value)};
        }
        return std::pair<NativeCallTrace, bool>{std::move(trace), retrying};
    };
    const auto dispatchGenerated = [&](NativeCallTrace trace, bool retrying,
                                       std::size_t partIndex, std::string_view boundary) {
        invokeResumableSourceCall(trace, retrying, true, partIndex);
        traceNativeIfRequested(trace.name, trace.location, trace.abi);
        ++result.nativeCallCount;
        if (!stopOnNative) {
            result.nativeCall = trace;
        }
        if (!stopOnNative && !trace.abi.yield) {
            return false;
        }
        result.reason = RuntimeResult::StopReason::FirstNativeCall;
        result.nativeCall = std::move(trace);
        result.stoppedAt = result.nativeCall->location;
        result.detail = result.nativeCall->abi.yield &&
                                !result.nativeCall->abi.yieldReason.empty()
                            ? result.nativeCall->abi.yieldReason
                            : std::string(boundary);
        return true;
    };

    while (instruction < script.statements.size() && result.steps < maxSteps) {
        // The retail BBLOOP at CS:046C calls BBCOMPLIN once, then checks
        // FLAGEXIT at CS:046F *before* compiling another source line.
        // Only the persistent PC-98 retail session models that outer loop;
        // independent run() calls remain isolated test/script executions.
        if (persistentContext != nullptr &&
            platform_ == ScriptPlatform::Pc98Japanese &&
            variable("FLAGEXIT") != 0) {
            result.reason = RuntimeResult::StopReason::EndOfScript;
            result.stoppedAt = script.statements[instruction].location;
            result.detail = "BBLOOP resident FLAGEXIT";
            deactivate();
            return result;
        }
        const auto& statement = script.statements[instruction];
        ++result.steps;
        try {
        prepareSourceLine(script, statement);
        const auto sourceLoopTarget = [&](const std::vector<PmToken>& expression) -> std::optional<std::size_t> {
            if (expression.empty()) throw Error("LOOP has no counter reference");
            const auto target = resolveReference(expression, 0, expression.size());
            const auto count = variable(target);
            if (count == 0) return std::nullopt;
            // BBCLRUN_TAG_EXT_LOOP / _D decrement a 16-bit CX, then JCXZ.
            const auto decremented = platform_ == ScriptPlatform::Pc98Japanese
                ? signedGuestWord(static_cast<std::uint16_t>(guestWordBits(count) - 1U))
                : checkedPmInt(static_cast<std::int64_t>(count) - 1, "LOOP counter");
            setVariable(target, decremented);
            if (decremented == 0) return std::nullopt;
            auto bodyStart = instruction;
            while (bodyStart > 0) {
                --bodyStart;
                const auto& candidate = script.statements[bodyStart];
                if (candidate.kind != PmStatementKind::Empty && candidate.indentation <= statement.indentation)
                    return bodyStart + 1;
            }
            if (!script.statements.empty() && script.statements.front().indentation > statement.indentation) return 0;
            throw Error("could not locate indented LOOP body");
        };
        switch (statement.kind) {
        case PmStatementKind::Empty:
        case PmStatementKind::Label:
            ++instruction;
            break;
        case PmStatementKind::Message: {
            if (!statement.sourceText) {
                ++instruction;
                break;
            }

            const auto messageParts = splitMessageParts(statement.tokens, script.platform, &script);
            // Source MESSAGE is a multi-native statement. A yielded TXT/TXA/
            // TXPAUSE must resume at its *part index*, not restart the entire
            // line. Using the ordinary inline cursor makes this state part of
            // the checkpointable VM context.
            bool suppressLineFeed = std::any_of(
                messageParts.begin(), messageParts.end(),
                [](const MessagePart& part) {
                    return part.kind == MessagePart::Kind::Directive &&
                           part.value == "@";
                });
            std::size_t partIndex = context->inlineCommand;
            const auto saveMessageCursor = [&](bool yielded) {
                if (persistentContext != nullptr && !stopOnNative) {
                    const bool retry = yielded && result.nativeCall &&
                        result.nativeCall->abi.yield &&
                        result.nativeCall->abi.repeatOnYield;
                    context->inlineCommand = partIndex + (retry ? 0U : 1U);
                }
                return yielded;
            };
            const auto appendCapture = [this](std::string_view value) {
                setStringVariable("PM2_VISUAL_TEXT",
                                  stringVariable("PM2_VISUAL_TEXT") +
                                      std::string(value));
            };
            const auto emitString = [&](const std::string& name,
                                        std::string value) {
                auto [trace, retrying] = makeResumableStringCall(
                    name, std::move(value), statement.location, partIndex);
                return saveMessageCursor(dispatchGenerated(
                    std::move(trace), retrying, partIndex, "message native boundary reached"));
            };
            const auto emitCall = [&](const std::string& name,
                                      const std::vector<std::vector<PmToken>>& arguments) {
                auto [trace, retrying] = makeResumableSourceCall(
                    name, arguments, statement.location, true, partIndex);
                return saveMessageCursor(dispatchGenerated(
                    std::move(trace), retrying, partIndex, "embedded message native boundary reached"));
            };
            const auto finishCapture = [&]() {
                setVariable("PM2_VISUAL_CAPTURE_ACTIVE", 0);
                return emitString("__PM2_VISUAL_TEXT",
                                  stringVariable("PM2_VISUAL_TEXT"));
            };

            bool enteredLocal = false;
            for (; partIndex < messageParts.size(); ++partIndex) {
                const auto& part = messageParts[partIndex];
                const bool capturing = variable("PM2_VISUAL_CAPTURE_ACTIVE") != 0;
                if (part.kind == MessagePart::Kind::Literal) {
                    if (capturing) {
                        appendCapture(part.value);
                    } else if (emitString("TXT", part.value)) {
                        return result;
                    }
                    continue;
                }
                if (part.kind == MessagePart::Kind::Call) {
                    if (const auto label = cachedTarget(statement, part.value)) {
                        bindLocalArguments(part.arguments);
                        // TEXTPUSH saves the continuation after TAG_TEXTCALL,
                        // including any following literal text on this line.
                        pushReturn(instruction, partIndex + 1);
                        enterTextTarget(*label);
                        enteredLocal = true;
                        break;
                    }
                    if (!capturing) {
                        if (emitCall(part.value, part.arguments)) {
                            return result;
                        }
                        continue;
                    }

                    // Visual-text capture blocks normally substitute @F/@R,
                    // but retain the four source text-format calls as well so
                    // a data variant cannot silently lose an embedded value.
                    if (part.value == "TXJP" && nativeApi_ && nativeApi_->hasFunction("TXJP")) {
                        if (emitCall(part.value, part.arguments)) return result;
                    } else if (part.value == "TXA" && !part.arguments.empty()) {
                        appendCapture(evaluateString(part.arguments.front()));
                    } else if ((part.value == "TXPOINT" || part.value == "TXGOLD" ||
                                part.value == "TXS2KETA") &&
                               !part.arguments.empty()) {
                        appendCapture(std::to_string(evaluate(part.arguments.front())));
                    } else {
                        throw Error("unsupported call inside @G text capture: " +
                                    part.value);
                    }
                    continue;
                }

                const auto& directive = part.value;
                if (directive == "G") {
                    setVariable("PM2_VISUAL_CAPTURE_ACTIVE", 1);
                    setStringVariable("PM2_VISUAL_TEXT", {});
                    setStringVariable("PM2_VISUAL_SOURCE_SCRIPT",
                                      statement.location.script);
                    setVariable("PM2_VISUAL_SOURCE_LINE",
                                static_cast<std::int32_t>(statement.location.line));
                } else if (directive == "@") {
                    suppressLineFeed = true;
                    if ((capturing || pendingSourceCallMatches("__PM2_VISUAL_TEXT",
                            statement.location, true, partIndex)) && finishCapture()) {
                        return result;
                    }
                } else if ((directive == "F" || directive == "R") && capturing) {
                    appendCapture(stringVariable(directive == "F" ? "NAME_FAMILY"
                                                                    : "NAME_FIRST"));
                } else if (directive == "P") {
                    if (emitCall("TXPAUSE", {})) {
                        return result;
                    }
                } else if (directive == "C") {
                    if (emitCall("TXCLR", {})) {
                        return result;
                    }
                } else if (directive == "L") {
                    if (emitCall("TXLF", {})) {
                        return result;
                    }
                } else if (directive == "T") {
                    // BBCOMPIL.ASM DIRECT_CMND_TIMER calls c_WID_TEXT_TIMER
                    // regardless of whether the directive follows dialogue
                    // or begins a line (retail EEWK44/45/50).
                    if (emitCall("__PM2_TEXT_TIMER", {})) {
                        return result;
                    }
                } else {
                    std::int32_t selected = 0;
                    const auto converted = std::from_chars(
                        directive.data(), directive.data() + directive.size(), selected);
                    if (converted.ec == std::errc{} &&
                        converted.ptr == directive.data() + directive.size() &&
                        selected >= 1 && selected <= 9) {
                        if (platform_ == ScriptPlatform::Pc98Japanese && nativeApi_ && nativeApi_->hasFunction("TXSLCT")) {
                            if (emitCall("TXSLCT", {{PmToken{PmTokenKind::Integer, std::to_string(selected), statement.location.line, statement.location.column}}})) return result;
                        } else {
                            setVariable("PM2_TX_CURRENT", selected);
                        }
                    } else if (!directive.empty() && platform_ != ScriptPlatform::Pc98Japanese) {
                        throw Error("unsupported PM-BASIC text directive: @" + directive);
                    }
                }
            }

            if (enteredLocal) break;
            if (variable("PM2_VISUAL_CAPTURE_ACTIVE") != 0) {
                if (!suppressLineFeed) {
                    appendCapture("\r\n");
                }
            } else if (!suppressLineFeed &&
                       // BBTEXT.ASM BBMES_KANJI emits an implicit LF only
                       // when the literal run reaches CR/TAG_BINSPACE.
                       // A terminal native/local call is dispatched by
                       // BBCOMPIL, which skips padding without a text LF.
                       // EVNT042: TXA(first) + separator + TXA(family),
                       // followed by @L, must advance exactly once.
                       !(script.platform == ScriptPlatform::Pc98Japanese &&
                         !messageParts.empty() &&
                         messageParts.back().kind == MessagePart::Kind::Call) &&
                       context->inlineCommand <= messageParts.size() &&
                       emitCall("TXLF", {})) {
                return result;
            }
            context->inlineCommand = 0;
            ++instruction;
            break;
        }
        case PmStatementKind::DirectCommand: {
            // Direct-command lines can also contain several native calls.
            // Preserve the part cursor across timer/user-input yields.
            const auto directParts = splitMessageParts(statement.tokens, script.platform);
            std::size_t partIndex = context->inlineCommand;
            const auto dispatchDirect = [&](NativeCallTrace trace, bool retrying,
                                            std::string_view boundary) {
                const bool yielded = dispatchGenerated(std::move(trace), retrying, partIndex, boundary);
                if (persistentContext != nullptr && !stopOnNative) {
                    const bool retry = yielded && result.nativeCall &&
                        result.nativeCall->abi.yield &&
                        result.nativeCall->abi.repeatOnYield;
                    context->inlineCommand = partIndex + (retry ? 0U : 1U);
                }
                return yielded;
            };
            for (; partIndex < directParts.size(); ++partIndex) {
                const auto& part = directParts[partIndex];
                if (part.kind == MessagePart::Kind::Call) {
                    auto [trace, retrying] = makeResumableSourceCall(
                        part.value, part.arguments, statement.location, true, partIndex);
                    if (dispatchDirect(std::move(trace), retrying,
                                       "direct command native boundary reached")) {
                        return result;
                    }
                    continue;
                }
                if (part.kind != MessagePart::Kind::Directive) {
                    if (part.kind == MessagePart::Kind::Literal && part.value == "@") {
                        continue;
                    }
                    throw Error("invalid PM-BASIC direct command");
                }
                const auto& directive = part.value;
                if (directive == "G") {
                    setVariable("PM2_VISUAL_CAPTURE_ACTIVE", 1);
                    setStringVariable("PM2_VISUAL_TEXT", {});
                    setStringVariable("PM2_VISUAL_SOURCE_SCRIPT",
                                      statement.location.script);
                    setVariable("PM2_VISUAL_SOURCE_LINE",
                                static_cast<std::int32_t>(statement.location.line));
                    continue;
                }
                if (directive == "@") {
                    if (platform_ == ScriptPlatform::Pc98Japanese &&
                        variable("PM2_VISUAL_CAPTURE_ACTIVE") == 0) continue;
                    setVariable("PM2_VISUAL_CAPTURE_ACTIVE", 0);
                    auto [trace, retrying] = makeResumableStringCall(
                        "__PM2_VISUAL_TEXT", stringVariable("PM2_VISUAL_TEXT"),
                        statement.location, partIndex);
                    if (dispatchDirect(std::move(trace), retrying,
                                       "visual text boundary reached")) {
                        return result;
                    }
                    continue;
                }
                if ((directive == "F" || directive == "R") &&
                    variable("PM2_VISUAL_CAPTURE_ACTIVE") != 0) {
                    setStringVariable(
                        "PM2_VISUAL_TEXT",
                        stringVariable("PM2_VISUAL_TEXT") +
                            stringVariable(directive == "F" ? "NAME_FAMILY"
                                                              : "NAME_FIRST"));
                    continue;
                }
                std::string nativeName;
                if (directive == "P") nativeName = "TXPAUSE";
                else if (directive == "C") nativeName = "TXCLR";
                else if (directive == "L") nativeName = "TXLF";
                else if (directive == "T") nativeName = "__PM2_TEXT_TIMER";
                if (!nativeName.empty()) {
                    auto [trace, retrying] = makeResumableSourceCall(
                        nativeName, {}, statement.location, true, partIndex);
                    if (dispatchDirect(std::move(trace), retrying,
                                       "direct text boundary reached")) {
                        return result;
                    }
                    continue;
                }
                std::int32_t selected = 0;
                const auto converted = std::from_chars(
                    directive.data(), directive.data() + directive.size(), selected);
                if (converted.ec == std::errc{} &&
                    converted.ptr == directive.data() + directive.size() &&
                    selected >= 1 && selected <= 9) {
                    if (platform_ == ScriptPlatform::Pc98Japanese && nativeApi_ && nativeApi_->hasFunction("TXSLCT")) {
                        auto [trace, retrying] = makeResumableSourceCall(
                            "TXSLCT", {{PmToken{PmTokenKind::Integer, std::to_string(selected), statement.location.line, statement.location.column}}}, statement.location, true, partIndex);
                        if (dispatchDirect(std::move(trace), retrying,
                                           "direct text style boundary reached")) return result;
                    } else {
                        setVariable("PM2_TX_CURRENT", selected);
                    }
                    continue;
                }
                if (!directive.empty() && platform_ != ScriptPlatform::Pc98Japanese) {
                    throw Error("unsupported PM-BASIC direct command: @" + directive);
                }
            }
            context->inlineCommand = 0;
            ++instruction;
            break;
        }
        case PmStatementKind::Declaration:
            if (platform_ != ScriptPlatform::Pc98Japanese) {
                executeDeclaration(statement);
            }
            ++instruction;
            break;
        case PmStatementKind::Assignment:
            executeAssignment(statement);
            ++instruction;
            break;
        case PmStatementKind::Call: {
            if (const auto label = cachedTarget(statement, statement.name)) {
                traceVm("call-local", statement,
                        statement.name + " -> " + std::to_string(label->instruction));
                bindLocalArguments(statement.arguments);
                pushReturn(instruction + 1, 0);
                enterTextTarget(*label);
                break;
            }
            auto [trace, retrying] = makeResumableSourceCall(
                statement.name, statement.arguments, statement.location, false, 0);
            invokeResumableSourceCall(trace, retrying, false, 0);
            traceNativeIfRequested(trace.name, trace.location, trace.abi);
            ++result.nativeCallCount;
            if (!stopOnNative) {
                result.nativeCall = trace;
            }
            if (stopOnNative || trace.abi.yield) {
                const auto detail = trace.abi.yield && !trace.abi.yieldReason.empty()
                                        ? trace.abi.yieldReason
                                        : "native boundary reached";
                // The native itself has completed.  Persist the next
                // instruction for a resumable host so input/event calls are
                // not invoked twice after the yield.
                if (persistentContext != nullptr && !stopOnNative &&
                    (!trace.abi.yield || !trace.abi.repeatOnYield)) {
                    ++instruction;
                }
                result.reason = RuntimeResult::StopReason::FirstNativeCall;
                result.nativeCall = std::move(trace);
                result.stoppedAt = statement.location;
                result.detail = detail;
                return result;
            }
            ++instruction;
            break;
        }
        case PmStatementKind::Return:
            if (returnStack.empty()) {
                result.reason = RuntimeResult::StopReason::EndOfScript;
                result.stoppedAt = statement.location;
                result.detail = "top-level RET";
                deactivate();
                return result;
            }
            if (returnStack.size() != context->returnInlineStack.size())
                throw Error("PM-BASIC return stack is inconsistent");
            clearTemporaryLocalStringRegisters();
            traceVm("ret", statement,
                    "to=" + std::to_string(returnStack.back()) +
                    " inline=" + std::to_string(context->returnInlineStack.back()));
            popReturn();
            break;
        case PmStatementKind::Goto: {
            const auto label = gotoTarget(statement, statement.name);
            if (!label) {
                result.reason = RuntimeResult::StopReason::UnsupportedStatement;
                result.stoppedAt = statement.location;
                result.detail = "unknown GOTO label: " + statement.name;
                deactivate();
                return result;
            }
            traceVm("goto", statement,
                    statement.name + " -> " + std::to_string(label->instruction));
            enterTextTarget(*label);
            break;
        }
        case PmStatementKind::If: {
            // The first command of a true inline IF may suspend with index 0.
            // The compiled source is already inside that IF; do not evaluate
            // its condition again when the native resumes (it may have changed
            // the very flag tested by the IF).
            const auto& pending = context->pendingSourceCall;
            const bool retryingFirstInline = pending.active && pending.inlineCommand &&
                pending.inlineCommandIndex == context->inlineCommand &&
                sameName(pending.location.script, statement.location.script) &&
                pending.location.line == statement.location.line &&
                pending.location.column == statement.location.column;
            const auto continuingInline = context->inlineCommand != 0 || retryingFirstInline;
            if (!continuingInline) {
                const auto condition = evaluateCondition(statement.condition);
                traceVm("if", statement, condition ? "true" : "false");
                if (!condition) {
                    if (!statement.inlineBody.empty() || statement.name == "?") {
                        ++instruction;
                        break;
                    }
                    auto next = instruction + 1;
                    while (next < script.statements.size()) {
                        const auto& candidate = script.statements[next];
                        if (candidate.kind == PmStatementKind::Empty ||
                            candidate.indentation > statement.indentation) {
                            ++next;
                        } else {
                            break;
                        }
                    }
                    instruction = next;
                    break;
                }
                if (statement.inlineBody.empty()) {
                    ++instruction;
                    break;
                }
            }

            const auto commands = splitInlineCommands(statement.inlineBody);
            if (commands.empty() || context->inlineCommand >= commands.size()) {
                context->inlineCommand = 0;
                ++instruction;
                break;
            }
            const auto commandIndex = context->inlineCommand;
            const auto& body = commands[commandIndex];
            traceVm("if-inline", statement,
                    "command=" + std::to_string(commandIndex) +
                    " body=" + join(body));
            if (body.front().kind == PmTokenKind::Text ||
                body.front().kind == PmTokenKind::String) {
                std::string message;
                for (std::size_t i = 0; i < body.size(); ++i) {
                    const auto& token = body[i];
                    if (token.kind == PmTokenKind::Text) {
                        message += token.lexeme;
                    } else if (token.kind == PmTokenKind::String) {
                        message += unquote(token.lexeme);
                    } else if (token.kind == PmTokenKind::At &&
                               i + 1 == body.size() - 1 &&
                               body[i + 1].kind == PmTokenKind::At) {
                        // @@ ends the source text without a line feed.
                        // WORKS_NAME, NAME_SHIGOTO and MEN_NAME use this
                        // inside a conditional text fragment.
                        ++i;
                    } else {
                        result.reason = RuntimeResult::StopReason::UnsupportedStatement;
                        result.stoppedAt = statement.location;
                        result.detail = "unsupported inline IF text expression";
                        deactivate();
                        return result;
                    }
                }

                auto [trace, retrying] = makeResumableStringCall(
                    "TXT", std::move(message), statement.location, commandIndex);
                invokeResumableSourceCall(trace, retrying, true, commandIndex);
                traceNativeIfRequested(trace.name, trace.location, trace.abi);
                ++result.nativeCallCount;
                if (!stopOnNative) {
                    result.nativeCall = trace;
                }
                if (stopOnNative || trace.abi.yield) {
                    if (persistentContext != nullptr &&
                        (!trace.abi.yield || !trace.abi.repeatOnYield)) {
                        if (commandIndex + 1 < commands.size()) {
                            context->inlineCommand = commandIndex + 1;
                        } else {
                            context->inlineCommand = 0;
                            ++instruction;
                        }
                    }
                    result.reason = RuntimeResult::StopReason::FirstNativeCall;
                    result.nativeCall = std::move(trace);
                    result.stoppedAt = result.nativeCall->location;
                    result.detail = result.nativeCall->abi.yield &&
                                            !result.nativeCall->abi.yieldReason.empty()
                                        ? result.nativeCall->abi.yieldReason
                                        : "inline message boundary reached";
                    return result;
                }
                if (commandIndex + 1 < commands.size()) {
                    context->inlineCommand = commandIndex + 1;
                } else {
                    context->inlineCommand = 0;
                    ++instruction;
                }
                break;
            }
            if (platform_ == ScriptPlatform::Pc98Japanese &&
                body.front().kind == PmTokenKind::At && body.size() == 2) {
                const auto& d = body[1].lexeme;
                std::string name;
                std::vector<std::vector<PmToken>> args;
                if (d == "P") name = "TXPAUSE";
                else if (d == "C") name = "TXCLR";
                else if (d == "L") name = "TXLF";
                else if (d == "T") name = "__PM2_TEXT_TIMER";
                else if (d.size() == 1 && d[0] >= '1' && d[0] <= '9') {
                    name = "TXSLCT";
                    args = {{PmToken{PmTokenKind::Integer, d, statement.location.line,
                                     statement.location.column}}};
                } else if (d == "G") {
                    throw Error("inline IF @G text capture requires a raw buffer");
                }
                bool yielded = false;
                if (!name.empty()) {
                    auto [trace, retrying] = makeResumableSourceCall(
                        name, args, statement.location, true, commandIndex);
                    yielded = dispatchGenerated(std::move(trace), retrying, commandIndex,
                                                "inline direct command boundary reached");
                    if (yielded && (stopOnNative || (result.nativeCall &&
                        result.nativeCall->abi.repeatOnYield))) return result;
                }
                if (commandIndex + 1 < commands.size()) context->inlineCommand = commandIndex + 1;
                else { context->inlineCommand = 0; ++instruction; }
                if (yielded) return result;
                break;
            }
            if (body.front().kind != PmTokenKind::Identifier) {
                result.reason = RuntimeResult::StopReason::UnsupportedStatement;
                result.stoppedAt = statement.location;
                result.detail = "unsupported inline IF body";
                deactivate();
                return result;
            }
            const auto command = body.front().lexeme;
            if (command == "GOTO") {
                if (body.size() < 2) {
                    throw Error("inline GOTO has no target");
                }
                const auto label = gotoTarget(statement, body[1].lexeme);
                if (!label) {
                    throw Error("inline GOTO has unknown label: " + body[1].lexeme);
                }
                enterTextTarget(*label);
                break;
            }
            if (command == "LOOP") {
                const std::vector<PmToken> expression(body.begin() + 1, body.end());
                const auto branch = sourceLoopTarget(expression);
                if (branch) { instruction = *branch; context->inlineCommand = 0; }
                else if (commandIndex + 1 < commands.size()) context->inlineCommand = commandIndex + 1;
                else { context->inlineCommand = 0; ++instruction; }
                break;
            }
            if (command == "LOAD") {
                const auto arguments = PmBasicParser::callArguments(body, 1, script.platform);
                result.reason = RuntimeResult::StopReason::ScriptLoad;
                result.loadTargets = resolveLoadTargets(arguments);
                result.stoppedAt = statement.location;
                result.detail = "script LOAD boundary reached";
                clearTemporaryLocalStringRegisters();
                context->inlineCommand = 0;
                deactivate();
                return result;
            }
            if (command == "END") {
                if (platform_ == ScriptPlatform::Pc98Japanese) setVariable("FLAGEXIT", 1);
                result.reason = RuntimeResult::StopReason::EndOfScript;
                result.stoppedAt = statement.location;
                result.detail = "END";
                deactivate();
                return result;
            }
            if (command == "RET" || command == "RETURN") {
                if (returnStack.empty()) {
                    result.reason = RuntimeResult::StopReason::EndOfScript;
                    result.stoppedAt = statement.location;
                    result.detail = "top-level inline RET";
                    deactivate();
                    return result;
                }
                if (returnStack.size() != context->returnInlineStack.size())
                    throw Error("PM-BASIC return stack is inconsistent");
                clearTemporaryLocalStringRegisters();
                popReturn();
                break;
            }
            const auto assignment = assignmentAt(body);
            if (assignment < body.size()) {
                PmStatement inlineAssignment;
                inlineAssignment.kind = PmStatementKind::Assignment;
                inlineAssignment.location = statement.location;
                inlineAssignment.name = join(body, 0, assignment);
                inlineAssignment.tokens = body;
                inlineAssignment.expression.assign(
                    body.begin() + static_cast<std::ptrdiff_t>(assignment), body.end());
                executeAssignment(inlineAssignment);
                if (commandIndex + 1 < commands.size()) {
                    context->inlineCommand = commandIndex + 1;
                } else {
                    context->inlineCommand = 0;
                    ++instruction;
                }
                break;
            }

            std::vector<std::vector<PmToken>> arguments;
            if (body.size() > 1 && body[1].kind == PmTokenKind::LeftParen) {
                arguments = PmBasicParser::callArguments(body, 1, script.platform);
            }
            if (const auto label = cachedTarget(statement, command)) {
                traceVm("if-call-local", statement,
                        command + " -> " + std::to_string(label->instruction));
                bindLocalArguments(arguments);
                if (commandIndex + 1 < commands.size()) {
                    pushReturn(instruction, commandIndex + 1);
                } else {
                    pushReturn(instruction + 1, 0);
                }
                enterTextTarget(*label);
                break;
            }
            auto [trace, retrying] = makeResumableSourceCall(
                command, arguments, statement.location, true, commandIndex);
            invokeResumableSourceCall(trace, retrying, true, commandIndex);
            traceNativeIfRequested(trace.name, trace.location, trace.abi);
            ++result.nativeCallCount;
            if (!stopOnNative) {
                result.nativeCall = trace;
            }
            if (stopOnNative || trace.abi.yield) {
                const auto detail = trace.abi.yield && !trace.abi.yieldReason.empty()
                                        ? trace.abi.yieldReason
                                        : "inline native boundary reached";
                if (persistentContext != nullptr && !stopOnNative &&
                    (!trace.abi.yield || !trace.abi.repeatOnYield)) {
                    if (commandIndex + 1 < commands.size()) {
                        context->inlineCommand = commandIndex + 1;
                    } else {
                        context->inlineCommand = 0;
                        ++instruction;
                    }
                }
                result.reason = RuntimeResult::StopReason::FirstNativeCall;
                result.nativeCall = std::move(trace);
                result.stoppedAt = statement.location;
                result.detail = detail;
                return result;
            }
            if (commandIndex + 1 < commands.size()) {
                context->inlineCommand = commandIndex + 1;
            } else {
                context->inlineCommand = 0;
                ++instruction;
            }
            break;
        }
        case PmStatementKind::Load:
            result.reason = RuntimeResult::StopReason::ScriptLoad;
            result.loadTargets = resolveLoadTargets(statement.arguments);
            result.stoppedAt = statement.location;
            result.detail = "script LOAD boundary reached";
            deactivate();
            return result;
        case PmStatementKind::Loop: {
            const auto branch = sourceLoopTarget(statement.expression);
            instruction = branch.value_or(instruction + 1);
            break;
        }
        case PmStatementKind::End:
            // Retail BBC_END (KOSO/BBCTOOL.ASM) writes the resident
            // FLAGEXIT word.  BBLOOP checks that word BEFORE AX and before
            // reloading MAINLOOP.  The original MZ code at CS:046F makes
            // the same ordering explicit.  A VM-only stop discarded this
            // observable source side effect.
            if (platform_ == ScriptPlatform::Pc98Japanese) {
                setVariable("FLAGEXIT", 1);
            }
            result.reason = RuntimeResult::StopReason::EndOfScript;
            result.stoppedAt = statement.location;
            result.detail = "END";
            deactivate();
            return result;
        case PmStatementKind::Unknown:
            result.reason = platform_ == ScriptPlatform::Pc98Japanese
                                ? RuntimeResult::StopReason::NotCompiledLine
                                : RuntimeResult::StopReason::UnsupportedStatement;
            result.stoppedAt = statement.location;
            result.detail = platform_ == ScriptPlatform::Pc98Japanese
                                ? "BBCOMPLIN: line was not compiled (TAG_NOTCOM, AX=1)"
                                : "execution for " + toString(statement.kind) +
                                      " is not implemented in the bootstrap runtime";
            deactivate();
            return result;
        }
        } catch (const SourceCompileFailure& error) {
            traceVm("not-compiled", statement, error.what());
            if (platform_ == ScriptPlatform::Pc98Japanese) {
                const auto key = sourceLineKey(statement);
                notCompiledSourceLines_.insert(key);
                preparedSourceLines_.erase({normalize(statement.location.script), statement.location.line});
                // No executable targets survive a failed physical line.
                const auto prefix = key + ":";
                for (auto it = compiledTextTargets_.lower_bound(prefix);
                     it != compiledTextTargets_.end() && it->first.starts_with(prefix);)
                    it = compiledTextTargets_.erase(it);
            }
            if (stopOnNative) throw;
            result.reason = RuntimeResult::StopReason::NotCompiledLine;
            result.stoppedAt = statement.location;
            result.detail = error.what();
            deactivate();
            return result;
        } catch (const Error& error) {
            if (stopOnNative) {
                throw;
            }
            // No recovery by advancing the instruction pointer. Once a
            // statement fails, continuing may corrupt game state while
            // making the later failure appear unrelated to the real cause.
            result.reason = RuntimeResult::StopReason::UnsupportedStatement;
            result.stoppedAt = statement.location;
            result.recoveredErrorAt = statement.location;
            result.recoveredError = error.what();
            result.detail = statement.location.script + ":" +
                std::to_string(statement.location.line) + ": " + error.what();
            traceVm("fatal-error", statement,
                    std::string(error.what()) + " tokens=" + join(statement.tokens));
            deactivate();
            return result;
        }
    }

    if (result.steps >= maxSteps) {
        result.reason = RuntimeResult::StopReason::StepLimit;
        result.detail = "step limit reached";
    } else {
        result.reason = RuntimeResult::StopReason::EndOfScript;
        result.detail = "end of script";
        deactivate();
    }
    return result;
}

RuntimeResult PmBasicRuntime::runUntilNative(const PmScript& script,
                                             std::size_t maxSteps) {
    return runInternal(script, maxSteps, true, nullptr);
}

RuntimeResult PmBasicRuntime::run(const PmScript& script, std::size_t maxSteps) {
    return runInternal(script, maxSteps, false, nullptr);
}

RuntimeResult PmBasicRuntime::resume(const PmScript& script, std::size_t maxSteps) {
    return runInternal(script, maxSteps, false, &context_);
}

void PmBasicRuntime::resetContext() noexcept {
    context_ = RuntimeContext{};
}

void PmBasicRuntime::beginSourceLoad() {
    context_ = RuntimeContext{};
    for (const auto& name : localSymbols_) {
        variables_.erase(name);
        stringVariables_.erase(name);
        stringPointers_.erase(name);
    }
    guestMemory_.clearLoadLocalSymbols();
    localSymbols_.clear();
    preparedSourceLines_.clear();
    compiledTextTargets_.clear();
    notCompiledSourceLines_.clear();
    resetPc98DefinitionWords(guestMemory_);
    guestMemory_.write16(kPc98TextStackCursorWord, 0);
    setVariable("PM2_STRINGSTACKPNT", 0);
    setVariable("PM2_STRINGSTACK_ERROR", 0);
}

void PmBasicRuntime::resetState() noexcept {
    context_ = RuntimeContext{};
    platform_.reset();
    guestMemory_ = PmBasicGuestMemory{};
    registerPc98CoreSourceGlobals(guestMemory_);
    variables_.clear();
    stringVariables_.clear();
    stringPointers_.clear();
    localSymbols_.clear();
    preparedSourceLines_.clear();
    compiledTextTargets_.clear();
    notCompiledSourceLines_.clear();
    abiState_ = PmBasicAbiState{};
}

bool PmBasicRuntime::hasActiveLocalCall(const PmScript& script,
                                        std::string_view label) const {
    if (!context_.active || !sameName(context_.scriptName, script.name)) return false;
    for (std::size_t frame = 0; frame < context_.returnStack.size(); ++frame) {
        const auto returnAddress = context_.returnStack[frame];
        const auto inlineReturn = frame < context_.returnInlineStack.size()
            ? context_.returnInlineStack[frame] : 0U;
        // Inline CALL stores either the same instruction with the next
        // command index, or the next instruction if it was the final command.
        if (inlineReturn == 0 && returnAddress == 0) continue;
        const auto callerIndex = inlineReturn ? returnAddress : returnAddress - 1;
        if (callerIndex >= script.statements.size()) continue;
        const auto& caller = script.statements[callerIndex];
        if (caller.kind == PmStatementKind::Call && sameName(caller.name, label)) return true;
        if (caller.kind == PmStatementKind::Message && inlineReturn != 0) {
            const auto parts = splitMessageParts(caller.tokens, script.platform, &script);
            if (inlineReturn <= parts.size() &&
                parts[inlineReturn - 1].kind == MessagePart::Kind::Call &&
                sameName(parts[inlineReturn - 1].value, label)) return true;
        }
        if (caller.kind != PmStatementKind::If) continue;
        const auto commands = splitInlineCommands(caller.inlineBody);
        if (commands.empty()) continue;
        const auto calledIndex = inlineReturn ? inlineReturn - 1 : commands.size() - 1;
        if (calledIndex < commands.size() && !commands[calledIndex].empty() &&
            commands[calledIndex].front().kind == PmTokenKind::Identifier &&
            sameName(commands[calledIndex].front().lexeme, label)) return true;
    }
    return false;
}

std::string toString(RuntimeResult::StopReason reason) {
    switch (reason) {
    case RuntimeResult::StopReason::FirstNativeCall: return "first-native-call";
    case RuntimeResult::StopReason::ScriptLoad: return "script-load";
    case RuntimeResult::StopReason::EndOfScript: return "end-of-script";
    case RuntimeResult::StopReason::StepLimit: return "step-limit";
    case RuntimeResult::StopReason::UnsupportedStatement: return "unsupported-statement";
    case RuntimeResult::StopReason::NotCompiledLine: return "not-compiled-line";
    }
    return "unsupported-statement";
}

} // namespace pm2
