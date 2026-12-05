#include "pm2/pmbasic_parser.hpp"
#include "pm2/pc98_asm_define_scan.hpp"

#include <algorithm>
#include <cctype>
#include <string_view>
#include <utility>

namespace pm2 {
namespace {

std::vector<std::string> splitRawLines(std::span<const std::uint8_t> source) {
    std::vector<std::string> lines(1);
    for (std::size_t cursor = 0; cursor < source.size(); ++cursor) {
        const auto byte = source[cursor];
        if (byte == 0x1aU || byte == 0x00U) {
            break;
        }
        if (byte == '\r' || byte == '\n') {
            if (byte == '\r' && cursor + 1 < source.size() && source[cursor + 1] == '\n') {
                ++cursor;
            }
            lines.emplace_back();
        } else {
            lines.back().push_back(static_cast<char>(byte));
        }
    }
    return lines;
}

std::size_t indentationOf(const std::string& line) {
    std::size_t result = 0;
    for (const auto byte : line) {
        if (byte == '\t') {
            result += 8U;
        } else if (byte == ' ') {
            ++result;
        } else {
            break;
        }
    }
    return result;
}

std::string_view standaloneLowercaseIdentifier(std::string_view raw) {
    while (!raw.empty() && (raw.front() == ' ' || raw.front() == '\t')) {
        raw.remove_prefix(1);
    }
    while (!raw.empty() && (raw.back() == ' ' || raw.back() == '\t')) {
        raw.remove_suffix(1);
    }
    if (raw.empty()) {
        return {};
    }

    bool sawLowercase = false;
    bool atStart = true;
    for (const auto byte : raw) {
        const auto ch = static_cast<unsigned char>(byte);
        const bool lower = ch >= 'a' && ch <= 'z';
        const bool upper = ch >= 'A' && ch <= 'Z';
        const bool digit = ch >= '0' && ch <= '9';
        const bool identifierStart = lower || upper || ch == '_' || ch == '$';
        const bool identifierContinue = identifierStart || digit;
        if ((atStart && !identifierStart) || (!atStart && !identifierContinue) || upper) {
            return {};
        }
        sawLowercase = sawLowercase || lower;
        atStart = false;
    }
    return sawLowercase ? raw : std::string_view{};
}

std::string_view standaloneExeLoadVersionCaption(std::string_view raw) {
    while (!raw.empty() && (raw.front() == ' ' || raw.front() == '\t')) {
        raw.remove_prefix(1);
    }
    while (!raw.empty() && (raw.back() == ' ' || raw.back() == '\t')) {
        raw.remove_suffix(1);
    }
    if (!raw.starts_with("EXELOAD")) {
        return {};
    }
    auto version = raw.substr(std::string_view("EXELOAD").size());
    while (!version.empty() && (version.front() == ' ' || version.front() == '\t')) {
        version.remove_prefix(1);
    }
    return version == "Ver.0.27" ? raw : std::string_view{};
}

std::string join(const std::vector<PmToken>& tokens,
                 std::size_t begin = 0,
                 std::size_t end = static_cast<std::size_t>(-1)) {
    end = std::min(end, tokens.size());
    std::string value;
    for (std::size_t i = begin; i < end; ++i) {
        value += tokens[i].lexeme;
    }
    return value;
}

bool isAssignmentOperator(const PmToken& token) {
    if (token.kind == PmTokenKind::Star) {
        return false;
    }
    if (token.kind != PmTokenKind::Operator) {
        return false;
    }
    return token.lexeme == "=" || token.lexeme == "+=" || token.lexeme == "-=" ||
           token.lexeme == "*=" || token.lexeme == "/=" || token.lexeme == "++" ||
           token.lexeme == "--";
}


std::size_t findAssignment(const std::vector<PmToken>& tokens);

bool hasTopLevelSourceText(const std::vector<PmToken>& tokens) {
    if (tokens.empty() || tokens.front().kind == PmTokenKind::Dot ||
        tokens.front().kind == PmTokenKind::Star) {
        return false;
    }

    std::size_t parens = 0;
    std::size_t brackets = 0;
    bool text = false;
    for (const auto& token : tokens) {
        if (token.kind == PmTokenKind::LeftParen) {
            ++parens;
            continue;
        }
        if (token.kind == PmTokenKind::RightParen && parens > 0) {
            --parens;
            continue;
        }
        if (token.kind == PmTokenKind::LeftBracket) {
            ++brackets;
            continue;
        }
        if (token.kind == PmTokenKind::RightBracket && brackets > 0) {
            --brackets;
            continue;
        }
        if (parens == 0 && brackets == 0 &&
            (token.kind == PmTokenKind::Text ||
             token.kind == PmTokenKind::String)) {
            text = true;
        }
    }
    if (!text) {
        return false;
    }

    // C1="..." is a normal string assignment, not an alphabet-mode text
    // line.  Likewise keep IF in the control-flow parser; retail dialogue is
    // placed in its indented body rather than in a compact IF expression.
    return findAssignment(tokens) == tokens.size() &&
           !(tokens.front().kind == PmTokenKind::Identifier &&
             tokens.front().lexeme == "IF");
}

std::size_t findAssignment(const std::vector<PmToken>& tokens) {
    std::size_t bracketDepth = 0;
    std::size_t parenDepth = 0;
    for (std::size_t i = 1; i < tokens.size(); ++i) {
        if (tokens[i].kind == PmTokenKind::LeftBracket) {
            ++bracketDepth;
        } else if (tokens[i].kind == PmTokenKind::RightBracket && bracketDepth > 0) {
            --bracketDepth;
        } else if (tokens[i].kind == PmTokenKind::LeftParen) {
            ++parenDepth;
        } else if (tokens[i].kind == PmTokenKind::RightParen && parenDepth > 0) {
            --parenDepth;
        } else if (bracketDepth == 0 && parenDepth == 0 && isAssignmentOperator(tokens[i])) {
            return i;
        }
    }
    return tokens.size();
}

std::vector<std::vector<PmToken>> parseArguments(const std::vector<PmToken>& tokens,
                                                 std::size_t leftParen,
                                                 ScriptPlatform platform) {
    std::vector<std::vector<PmToken>> result;
    if (leftParen >= tokens.size() || tokens[leftParen].kind != PmTokenKind::LeftParen) {
        return result;
    }
    const bool sourcePc98 = platform == ScriptPlatform::Pc98Japanese;
    std::vector<PmToken> current;
    std::size_t parenDepth = 1;
    std::size_t bracketDepth = 0;
    for (std::size_t i = leftParen + 1; i < tokens.size(); ++i) {
        const auto& token = tokens[i];
        // STK_CALL_SET_LOOP uses SKIP_SPACE_CMMA, not a positional CSV
        // parser. Whitespace between complete operands starts a new slot;
        // repeated/leading/trailing commas never allocate a zero operand.
        // Keep explicit arithmetic extensions (e.g. SI+1) compatible.
        if (sourcePc98 && parenDepth == 1 && bracketDepth == 0 && !current.empty()) {
            const auto& last = current.back();
            const bool complete = last.kind == PmTokenKind::Identifier ||
                last.kind == PmTokenKind::Integer || last.kind == PmTokenKind::String ||
                last.kind == PmTokenKind::RightBracket || last.kind == PmTokenKind::RightParen;
            const bool beginsOperand = token.kind == PmTokenKind::Identifier ||
                token.kind == PmTokenKind::Integer || token.kind == PmTokenKind::String ||
                (token.kind == PmTokenKind::Operator && (token.lexeme == "+" || token.lexeme == "-") &&
                 i + 1 < tokens.size() && tokens[i+1].kind == PmTokenKind::Integer &&
                 tokens[i+1].column == token.column + 1);
            if (complete && beginsOperand && token.line == last.line &&
                token.column > last.column + last.lexeme.size()) {
                result.push_back(std::move(current));
                current.clear();
            }
        }
        if (token.kind == PmTokenKind::LeftParen) {
            ++parenDepth;
            current.push_back(token);
        } else if (token.kind == PmTokenKind::RightParen) {
            if (--parenDepth == 0) {
                if (!current.empty() || (!sourcePc98 && !result.empty())) {
                    result.push_back(std::move(current));
                }
                return result;
            }
            current.push_back(token);
        } else if (token.kind == PmTokenKind::LeftBracket) {
            ++bracketDepth;
            current.push_back(token);
        } else if (token.kind == PmTokenKind::RightBracket) {
            if (bracketDepth > 0) {
                --bracketDepth;
            }
            current.push_back(token);
        } else if (token.kind == PmTokenKind::Comma && parenDepth == 1 && bracketDepth == 0) {
            if (!current.empty() || !sourcePc98) result.push_back(std::move(current));
            current.clear();
        } else {
            current.push_back(token);
        }
    }
    if (!current.empty()) {
        result.push_back(std::move(current));
    }
    return result;
}

// PM-BASIC source is line-oriented, but the original compiler accepts a
// compact command chain on one physical line.  The retail scripts use this
// heavily for animation and table setup, for example:
//
//     BP="..." TBLSET2(...)
//     PTBK(0)PTLD("OPN01L")
//     C3++ GOLDOPEN(1,C3)
//
// Keep IF lines intact because their body has its own control-flow grammar;
// split the other unambiguous top-level boundaries before classifying each
// command into the IR.
std::vector<std::vector<PmToken>> splitTopLevelCommands(
    const std::vector<PmToken>& tokens) {
    if (tokens.empty()) {
        return { { } };
    }
    // BBDEFINE returns at the next MARKDEF and LINEALZE loops back.
    // A declaration chain allocates every symbol, not just the first one.
    if (tokens.front().kind == PmTokenKind::Dot) {
        std::vector<std::vector<PmToken>> declarations;
        std::size_t begin = 0;
        std::size_t brackets = 0;
        for (std::size_t i = 1; i < tokens.size(); ++i) {
            if (tokens[i].kind == PmTokenKind::LeftBracket) ++brackets;
            else if (tokens[i].kind == PmTokenKind::RightBracket && brackets) --brackets;
            else if (tokens[i].kind == PmTokenKind::Dot && brackets == 0) {
                declarations.emplace_back(tokens.begin() + begin, tokens.begin() + i);
                begin = i;
            }
        }
        declarations.emplace_back(tokens.begin() + begin, tokens.end());
        return declarations;
    }
    if ((tokens.front().kind != PmTokenKind::Identifier &&
         tokens.front().kind != PmTokenKind::At) ||
        tokens.front().lexeme == "IF") {
        return {tokens};
    }
    const auto firstDirective = std::find_if(tokens.begin(), tokens.end(),
        [](const PmToken& token) { return token.kind == PmTokenKind::At; });
    if (firstDirective != tokens.end() &&
        (hasTopLevelSourceText(tokens) ||
         std::adjacent_find(firstDirective, tokens.end(),
             [](const PmToken& left, const PmToken& right) {
                 return left.kind == PmTokenKind::At && right.kind == PmTokenKind::At;
             }) != tokens.end())) {
        return {tokens};
    }

    std::vector<std::vector<PmToken>> result;
    std::vector<PmToken> current;
    std::size_t parenDepth = 0;
    std::size_t bracketDepth = 0;
    bool assignment = false;

    const auto pushCurrent = [&]() {
        if (!current.empty()) {
            result.push_back(std::move(current));
            current.clear();
        }
    };

    for (std::size_t index = 0; index < tokens.size(); ++index) {
        const auto& token = tokens[index];
        // BBCOMPIL DIRECT_CMND consumes the directive byte and returns to
        // the command stream, e.g. TIMER1(30) @C WAIT1XX in OPENING.
        if (token.kind == PmTokenKind::At && index + 1 < tokens.size() &&
            parenDepth == 0 && bracketDepth == 0) {
            if (!current.empty() && current.front().kind != PmTokenKind::At)
                pushCurrent();
            current.push_back(token);
            current.push_back(tokens[++index]);
            assignment = false;
            continue;
        }
        if (!current.empty() && current.front().kind == PmTokenKind::At)
            pushCurrent();
        bool boundary = false;
        if (token.kind == PmTokenKind::Identifier && !current.empty() &&
            parenDepth == 0 && bracketDepth == 0) {
            const auto previous = current.back().kind;
            const auto previousLexeme = current.back().lexeme;
            const bool startsCall = index + 1 < tokens.size() &&
                                    tokens[index + 1].kind == PmTokenKind::LeftParen;
            std::size_t assignmentOperator = index + 1;
            if (assignmentOperator < tokens.size() &&
                tokens[assignmentOperator].kind == PmTokenKind::LeftBracket) {
                std::size_t depth = 0;
                do {
                    if (tokens[assignmentOperator].kind == PmTokenKind::LeftBracket) {
                        ++depth;
                    } else if (tokens[assignmentOperator].kind == PmTokenKind::RightBracket &&
                               depth > 0U) {
                        --depth;
                    }
                    ++assignmentOperator;
                } while (assignmentOperator < tokens.size() && depth > 0U);
            }
            const bool startsAssignment = assignmentOperator < tokens.size() &&
                                          isAssignmentOperator(tokens[assignmentOperator]);
            const bool afterValue = previous == PmTokenKind::Integer ||
                                    previous == PmTokenKind::String ||
                                    (previous == PmTokenKind::Identifier && assignment) ||
                                    previous == PmTokenKind::RightBracket ||
                                    previous == PmTokenKind::RightParen ||
                                    (previous == PmTokenKind::Operator &&
                                     (previousLexeme == "++" || previousLexeme == "--"));
            const bool plainCommand = previous == PmTokenKind::Identifier && !assignment;
            boundary = startsCall && (afterValue || plainCommand || assignment);
            boundary = boundary || (startsAssignment && afterValue);
            // A completed assignment operand or call cannot be followed by
            // a second identifier without an operator in PM-BASIC. The next
            // identifier may be any source routine, not just PTLD/TXA/TXFACE.
            const bool waitingForControlOperand = current.size() == 1 &&
                (current.front().lexeme == "GOTO" || current.front().lexeme == "LOOP" ||
                 current.front().lexeme == "LOAD");
            boundary = boundary || (afterValue && !waitingForControlOperand) ||
                (plainCommand && !waitingForControlOperand && !hasTopLevelSourceText(tokens));
            if (waitingForControlOperand) boundary = false;
        }

        if (boundary) {
            pushCurrent();
            assignment = false;
        }
        current.push_back(token);

        if (token.kind == PmTokenKind::LeftParen) {
            ++parenDepth;
        } else if (token.kind == PmTokenKind::RightParen && parenDepth > 0) {
            --parenDepth;
        } else if (token.kind == PmTokenKind::LeftBracket) {
            ++bracketDepth;
        } else if (token.kind == PmTokenKind::RightBracket && bracketDepth > 0) {
            --bracketDepth;
        }
        if (parenDepth == 0 && bracketDepth == 0 &&
            isAssignmentOperator(token)) {
            assignment = true;
        }
    }
    pushCurrent();
    return result;
}

PmStatement parseLine(const std::string& scriptName,
                      std::size_t lineNumber,
                      const std::string& raw,
                      std::vector<PmToken> tokens,
                      ScriptPlatform platform) {
    PmStatement statement;
    statement.location = {scriptName, lineNumber, 1};
    statement.indentation = indentationOf(raw);
    statement.raw = raw;
    statement.tokens = std::move(tokens);
    if (statement.tokens.empty()) {
        statement.kind = PmStatementKind::Empty;
        return statement;
    }
    statement.location.column = statement.tokens.front().column;
    // QUESTION_IF and QES_JUMP_SCH: false skips only the physical line.
    const bool quickIf = platform == ScriptPlatform::Pc98Japanese &&
        statement.tokens.front().kind == PmTokenKind::Text &&
        statement.tokens.front().lexeme == "?" && statement.tokens.size() > 1 &&
        (statement.tokens[1].kind == PmTokenKind::LeftParen ||
         statement.tokens[1].kind == PmTokenKind::Identifier);
    if (quickIf) {
        statement.tokens.front().kind = PmTokenKind::Identifier;
        statement.tokens.front().lexeme = "IF";
    }
    const auto& first = statement.tokens.front();

    // Lowercase identifiers on their own are source text in the PC-98
    // scripts (for example EESTAF's standalone "kg" and "cm" labels).
    // Keep their original spelling for rendering; parenthesized native calls
    // still follow the strict native-call path below.
    if (statement.tokens.size() == 1U && first.kind == PmTokenKind::Identifier) {
        if (const auto text = standaloneLowercaseIdentifier(raw); !text.empty()) {
            statement.kind = PmStatementKind::Message;
            statement.sourceText = true;
            statement.tokens.front().kind = PmTokenKind::Text;
            statement.tokens.front().lexeme = std::string(text);
            return statement;
        }
    }

    // EESTAF's credits print this source-confirmed ASCII caption as text. The
    // lexer sees its version punctuation and words as identifiers/numbers, so
    // preserve the original caption as one literal instead of calling EXELOAD.
    if (const auto caption = standaloneExeLoadVersionCaption(raw);
        !caption.empty()) {
        statement.kind = PmStatementKind::Message;
        statement.sourceText = true;
        statement.tokens.resize(1);
        statement.tokens.front().kind = PmTokenKind::Text;
        statement.tokens.front().lexeme = std::string(caption);
        return statement;
    }

    if (first.kind == PmTokenKind::Dot) {
        statement.kind = PmStatementKind::Declaration;
        if (statement.tokens.size() > 1 &&
            statement.tokens[1].kind == PmTokenKind::Identifier) {
            statement.name = statement.tokens[1].lexeme;
            const auto assignment = findAssignment(statement.tokens);
            if (assignment < statement.tokens.size()) {
                statement.expression.assign(statement.tokens.begin() +
                                                static_cast<std::ptrdiff_t>(assignment + 1),
                                            statement.tokens.end());
            }
        }
        return statement;
    }
    if (first.kind == PmTokenKind::Star) {
        statement.kind = PmStatementKind::Label;
        if (statement.tokens.size() > 1 &&
            statement.tokens[1].kind == PmTokenKind::Identifier) {
            statement.name = statement.tokens[1].lexeme;
        }
        return statement;
    }
    // KOSOTEXT permits print functions inside a physical dialogue line, for
    // example `...TXA(NAME_FIRST)...`.  A line may also begin with TXA and
    // continue with literal Shift-JIS text.  Preserve the complete token
    // stream as one executable message so the runtime can emit every segment
    // in source order instead of dropping either the call or the suffix.
    if (hasTopLevelSourceText(statement.tokens)) {
        statement.kind = PmStatementKind::Message;
        statement.sourceText = true;
        return statement;
    }
    if (first.kind == PmTokenKind::At) {
        statement.kind = PmStatementKind::DirectCommand;
        statement.name = join(statement.tokens, 1);
        return statement;
    }
    if (first.kind == PmTokenKind::Text || first.kind == PmTokenKind::String) {
        statement.kind = PmStatementKind::Message;
        statement.sourceText = true;
        return statement;
    }
    if (first.kind != PmTokenKind::Identifier) {
        // PM-BASIC files also carry line-oriented data tables (for example,
        // SSDNCIN begins rows with a numeric dancer id). Preserve that
        // source-confirmed row shape. Other leading operators/delimiters are
        // not table rows: retain them as unsupported so the VM fails closed
        // instead of silently skipping a malformed executable statement.
        statement.kind = first.kind == PmTokenKind::Integer
                             ? PmStatementKind::Message
                             : PmStatementKind::Unknown;
        return statement;
    }

    for (std::size_t i = 1; i < statement.tokens.size(); ++i) {
        if (first.lexeme != "IF" &&
            statement.tokens[i - 1].kind == PmTokenKind::At &&
            statement.tokens[i].kind == PmTokenKind::At) {
            statement.kind = PmStatementKind::Message;
            statement.name.clear();
            return statement;
        }
    }

    statement.name = first.lexeme;
    if (first.lexeme == "IF") {
        statement.kind = PmStatementKind::If;
        if (quickIf) statement.name = "?";
        std::size_t cursor = 1;
        // SET_IF_CMDSET accepts a single unparenthesized predicate.
        if (platform == ScriptPlatform::Pc98Japanese && cursor < statement.tokens.size() &&
            statement.tokens[cursor].kind == PmTokenKind::Identifier) {
            const auto operand = [&]() {
                if (cursor < statement.tokens.size() && statement.tokens[cursor].kind == PmTokenKind::Operator &&
                    (statement.tokens[cursor].lexeme == "+" || statement.tokens[cursor].lexeme == "-")) ++cursor;
                if (cursor >= statement.tokens.size()) return;
                ++cursor;
                if (cursor < statement.tokens.size() && statement.tokens[cursor].kind == PmTokenKind::LeftBracket) {
                    int depth = 0;
                    do { const auto k=statement.tokens[cursor++].kind;
                        if(k==PmTokenKind::LeftBracket)++depth;
                        else if(k==PmTokenKind::RightBracket)--depth;
                    } while(cursor<statement.tokens.size() && depth>0);
                }
            };
            operand();
            if (cursor < statement.tokens.size() && statement.tokens[cursor].kind == PmTokenKind::Operator &&
                statement.tokens[cursor].lexeme != "+" && statement.tokens[cursor].lexeme != "-") {
                const auto op=statement.tokens[cursor++].lexeme;
                if(op=="=" && cursor<statement.tokens.size() && statement.tokens[cursor].kind==PmTokenKind::Operator &&
                   (statement.tokens[cursor].lexeme=="<" || statement.tokens[cursor].lexeme==">")) ++cursor;
                operand();
            }
            statement.condition.push_back({PmTokenKind::LeftParen,"(",lineNumber,first.column});
            statement.condition.insert(statement.condition.end(),statement.tokens.begin()+1,statement.tokens.begin()+cursor);
            statement.condition.push_back({PmTokenKind::RightParen,")",lineNumber,first.column});
            statement.inlineBody.assign(statement.tokens.begin()+cursor,statement.tokens.end());
            return statement;
        }
        std::size_t depth = 0;
        bool sawCondition = false;
        for (; cursor < statement.tokens.size(); ++cursor) {
            const auto& token = statement.tokens[cursor];
            if (token.kind == PmTokenKind::LeftParen) {
                ++depth;
                sawCondition = true;
            }
            if (sawCondition) {
                statement.condition.push_back(token);
            }
            if (token.kind == PmTokenKind::RightParen && depth > 0) {
                --depth;
                if (depth == 0 && cursor + 1 < statement.tokens.size() &&
                    statement.tokens[cursor + 1].kind != PmTokenKind::LeftParen) {
                    ++cursor;
                    break;
                }
            }
        }
        if (cursor < statement.tokens.size()) {
            statement.inlineBody.assign(statement.tokens.begin() +
                                            static_cast<std::ptrdiff_t>(cursor),
                                        statement.tokens.end());
        }
        return statement;
    }
    if (first.lexeme == "GOTO") {
        statement.kind = PmStatementKind::Goto;
        statement.name = statement.tokens.size() > 1 ? statement.tokens[1].lexeme : std::string{};
        return statement;
    }
    if (first.lexeme == "LOAD") {
        statement.kind = PmStatementKind::Load;
        statement.arguments = parseArguments(statement.tokens, 1, platform);
        return statement;
    }
    if (first.lexeme == "RET" || first.lexeme == "RETURN") {
        statement.kind = PmStatementKind::Return;
        return statement;
    }
    if (first.lexeme == "LOOP") {
        statement.kind = PmStatementKind::Loop;
        statement.expression.assign(statement.tokens.begin() + 1, statement.tokens.end());
        return statement;
    }
    if (first.lexeme == "END") {
        statement.kind = PmStatementKind::End;
        return statement;
    }

    const auto assignment = findAssignment(statement.tokens);
    if (assignment < statement.tokens.size()) {
        statement.kind = PmStatementKind::Assignment;
        statement.name = join(statement.tokens, 0, assignment);
        statement.expression.assign(statement.tokens.begin() +
                                        static_cast<std::ptrdiff_t>(assignment),
                                    statement.tokens.end());
        return statement;
    }

    statement.kind = PmStatementKind::Call;
    if (statement.tokens.size() > 1 &&
        statement.tokens[1].kind == PmTokenKind::LeftParen) {
        statement.arguments = parseArguments(statement.tokens, 1, platform);
    }
    return statement;
}

} // namespace

std::vector<std::vector<PmToken>> PmBasicParser::callArguments(
    const std::vector<PmToken>& tokens, std::size_t leftParen, ScriptPlatform platform) {
    return parseArguments(tokens, leftParen, platform);
}

PmScript PmBasicParser::parse(std::string scriptName,
                              std::span<const std::uint8_t> source,
                              ScriptPlatform platform) {
    PmScript script;
    script.name = std::move(scriptName);
    script.platform = platform;
    if (platform == ScriptPlatform::Pc98Japanese)
        script.rawSource.emplace(source.begin(), source.end());

    const auto rawLines = splitRawLines(source);
    const auto allTokens = PmBasicLexer::lex(source, platform);
    std::vector<std::vector<PmToken>> lineTokens(rawLines.size());
    for (const auto& token : allTokens) {
        if (token.kind != PmTokenKind::Newline && token.kind != PmTokenKind::End &&
            token.line >= 1 && token.line <= lineTokens.size()) {
            lineTokens[token.line - 1].push_back(token);
        }
    }

    script.statements.reserve(rawLines.size());
    std::size_t rawOffset = 0;
    for (std::size_t line = 0; line < rawLines.size(); ++line) {
        // Preserve the pre-existing ASCII credits-caption compatibility path
        // before applying general bare-command chaining.
        auto commandParts = !standaloneExeLoadVersionCaption(rawLines[line]).empty()
            ? std::vector<std::vector<PmToken>>{lineTokens[line]}
            : splitTopLevelCommands(lineTokens[line]);
        // BBJPGET blanks the mark and name, not the rest of the line.
        // Preserve a label marker in IR and parse the following commands.
        if (platform == ScriptPlatform::Pc98Japanese && !lineTokens[line].empty() &&
            lineTokens[line].front().kind == PmTokenKind::Star) {
            const auto& tokens = lineTokens[line];
            const auto markEnd = tokens.front().column;
            asm98::DefinitionScan scan(std::string_view(rawLines[line]).substr(markEnd));
            scan.symbol();
            const auto nameEnd = markEnd + scan.position();
            auto tail = tokens.begin() + 1;
            while (tail != tokens.end() && tail->column <= nameEnd) ++tail;
            // A name that ends inside a lexer token needs byte-level reparsing;
            // keep that unusual case outside this translation.
            commandParts.clear();
            commandParts.emplace_back(tokens.begin(), tail);
            if (tail != tokens.end()) {
                auto rest = splitTopLevelCommands(std::vector<PmToken>(tail, tokens.end()));
                commandParts.insert(commandParts.end(), rest.begin(), rest.end());
            }
        }
        for (const auto& part : commandParts) {
            auto statement = parseLine(script.name, line + 1, rawLines[line], part, platform);
            if (platform == ScriptPlatform::Pc98Japanese) statement.sourceLineOffset = rawOffset;
            const auto index = script.statements.size();
            if (statement.kind == PmStatementKind::Label) {
                if (statement.name.empty()) {
                    script.diagnostics.push_back(
                        {statement.location, "label has no name"});
                } else if (!script.labels.emplace(statement.name, index).second) {
                    script.diagnostics.push_back(
                        {statement.location, "duplicate label: " + statement.name});
                }
            }
            script.statements.push_back(std::move(statement));
        }
        rawOffset += rawLines[line].size();
        if (rawOffset < source.size() && source[rawOffset] == '\r') ++rawOffset;
        if (rawOffset < source.size() && source[rawOffset] == '\n') ++rawOffset;
    }
    return script;
}

std::string toString(PmStatementKind kind) {
    switch (kind) {
    case PmStatementKind::Empty: return "empty";
    case PmStatementKind::Declaration: return "declaration";
    case PmStatementKind::Label: return "label";
    case PmStatementKind::Assignment: return "assignment";
    case PmStatementKind::If: return "if";
    case PmStatementKind::Goto: return "goto";
    case PmStatementKind::Load: return "load";
    case PmStatementKind::Return: return "return";
    case PmStatementKind::Loop: return "loop";
    case PmStatementKind::End: return "end";
    case PmStatementKind::DirectCommand: return "direct";
    case PmStatementKind::Call: return "call";
    case PmStatementKind::Message: return "message";
    case PmStatementKind::Unknown: return "unknown";
    }
    return "unknown";
}

} // namespace pm2
