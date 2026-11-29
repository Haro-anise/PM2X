#pragma once

#include <cstdint>
#include <map>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace pm2 {

using Pc98GlyphKey = std::uint32_t;

// ANK and half-width kana occupy separate PC-98 character-generator banks.
// Full-width keys are JIS X 0208 row/cell pairs (row in the high byte).
inline constexpr Pc98GlyphKey kPc98AnkGlyphBase = 0x00010000U;
inline constexpr Pc98GlyphKey kPc98KanaGlyphBase = 0x00020000U;

struct Pc98GlyphBitmap {
    int width{};
    int height{};
    // One byte per pixel; zero is transparent and non-zero is text ink.
    std::vector<std::uint8_t> coverage;
};

// The PC-98 glyph atlas (installed as FONT.BMP) is a 2048x2048 1-bit glyph sheet. Its top strip
// stores 8x16 ANK/kana glyphs. Full-width glyphs use the PC-98 KCG dump
// geometry: JIS row selects the horizontal 16-pixel bank and JIS cell the
// vertical 16-pixel slot (not a conventional row-major JIS atlas).
// KOSO2/VRTEXT.ASM PTN8T/PTN16T: per-glyph inverted-mask thickening.
// The output retains the source cell width and has 18 rows (the last row is
// transparent).  Unlike a screen-wide dilation it cannot bleed into the
// preceding/next cell or above the glyph origin.
std::vector<std::uint8_t> pc98VtxFuchiMask(const Pc98GlyphBitmap& glyph);

struct Pc98GlyphAtlas {
    std::map<Pc98GlyphKey, Pc98GlyphBitmap> glyphs;
};

bool decodePc98JpnFontBmp(std::span<const std::uint8_t> bmp,
                          Pc98GlyphAtlas& atlas,
                          std::string& error);
bool loadPc98JpnFontBmpFile(std::string_view path,
                            Pc98GlyphAtlas& atlas,
                            std::string& error);

struct Pc98TextToken {
    Pc98GlyphKey glyph{};
    bool lineBreak{};
    std::uint8_t sourceByte0{};
    std::uint8_t sourceByte1{};
    std::uint8_t sourceByteCount{};
};

struct Pc98TextPlacement {
    Pc98TextToken token;
    int byteColumn{};
    int row{};
};

struct Pc98TalkerTextLayout {
    std::vector<Pc98TextPlacement> glyphs;
    int scrollCount{};
};

bool decodePc98Text(std::string_view shiftJis,
                    std::vector<Pc98TextToken>& output,
                    std::string& error);
// VTXPRA's native byte contract: '@' starts a new glyph-height row and any
// byte below 0x20 terminates the string. The host decoder above is unchanged.
bool decodePc98VtxText(std::string_view shiftJis,
                       std::vector<Pc98TextToken>& output,
                       std::string& error);
// TALKER.ASM's MAX_CLM/MAX_LIN byte-column flow, including the retail
// punctuation exceptions and row-scroll behavior. initialByteColumn models
// the source cursor when a caller has already advanced it before printing.
bool layoutPc98TalkerText(std::string_view shiftJis, int maxByteColumns,
                          int maxLines, int initialByteColumn,
                          Pc98TalkerTextLayout& output,
                          std::string& error);
void applyPc98OriginalQuoteGlyphs(Pc98GlyphAtlas& atlas);
// Converts the PC-98/JIS X 0208 Shift-JIS byte stream at the font boundary.
// The retail/session state continues to retain its source-encoded bytes.
bool pc98_shift_jis_to_utf8(std::string_view shiftJis,
                            std::string& utf8,
                            std::string& error);
int pc98GlyphCellWidth(Pc98GlyphKey glyph,
                       int fullWidthCellWidth) noexcept;
std::string formatPc98FullWidthDecimal(std::int32_t value,
                                       bool goldSuffix = false);

} // namespace pm2
