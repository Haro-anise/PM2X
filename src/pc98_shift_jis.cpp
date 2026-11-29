#include "pm2/pc98_text.hpp"

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace pm2 {
namespace {

constexpr std::size_t kJisSide = 94U;
constexpr std::array<char32_t, kJisSide * kJisSide> kJis0208ToUnicode{{
#include "pc98_jis0208_unicode_table.inc"
}};

void appendUtf8(char32_t codepoint, std::string& output) {
    if (codepoint <= 0x7fU) {
        output.push_back(static_cast<char>(codepoint));
    } else if (codepoint <= 0x7ffU) {
        output.push_back(static_cast<char>(0xc0U | (codepoint >> 6U)));
        output.push_back(static_cast<char>(0x80U | (codepoint & 0x3fU)));
    } else if (codepoint <= 0xffffU) {
        output.push_back(static_cast<char>(0xe0U | (codepoint >> 12U)));
        output.push_back(static_cast<char>(0x80U | ((codepoint >> 6U) & 0x3fU)));
        output.push_back(static_cast<char>(0x80U | (codepoint & 0x3fU)));
    } else {
        output.push_back(static_cast<char>(0xf0U | (codepoint >> 18U)));
        output.push_back(static_cast<char>(0x80U | ((codepoint >> 12U) & 0x3fU)));
        output.push_back(static_cast<char>(0x80U | ((codepoint >> 6U) & 0x3fU)));
        output.push_back(static_cast<char>(0x80U | (codepoint & 0x3fU)));
    }
}

} // namespace

bool pc98_shift_jis_to_utf8(std::string_view shiftJis,
                            std::string& utf8,
                            std::string& error) {
    utf8.clear();
    error.clear();
    std::vector<Pc98TextToken> tokens;
    if (!decodePc98Text(shiftJis, tokens, error)) return false;

    std::string converted;
    converted.reserve(shiftJis.size() * 2U);
    for (const auto& token : tokens) {
        if (token.lineBreak) {
            converted.push_back('\n');
            continue;
        }
        const auto bank = token.glyph & 0xffff0000U;
        char32_t codepoint{};
        if (bank == kPc98AnkGlyphBase) {
            codepoint = static_cast<char32_t>(token.glyph & 0xffU);
        } else if (bank == kPc98KanaGlyphBase) {
            const auto byte = token.glyph & 0xffU;
            if (byte < 0xa1U || byte > 0xdfU) {
                error = "PC-98 half-width kana key is outside Shift-JIS range";
                return false;
            }
            codepoint = static_cast<char32_t>(0xff61U + byte - 0xa1U);
        } else {
            const auto row = (token.glyph >> 8U) & 0xffU;
            const auto cell = token.glyph & 0xffU;
            if (row < 0x21U || row > 0x7eU ||
                cell < 0x21U || cell > 0x7eU) {
                error = "PC-98 JIS glyph key is outside JIS X 0208";
                return false;
            }
            const auto index = static_cast<std::size_t>(row - 0x21U) * kJisSide +
                               static_cast<std::size_t>(cell - 0x21U);
            codepoint = kJis0208ToUnicode[index];
            if (codepoint == 0U) {
                error = "PC-98 JIS X 0208 cell has no Unicode mapping";
                return false;
            }
        }
        appendUtf8(codepoint, converted);
    }
    utf8 = std::move(converted);
    return true;
}

} // namespace pm2
