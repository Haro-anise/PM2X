#include "pm2/pc98_text.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <fstream>
#include <iterator>
#include <string>
#include <utility>

namespace pm2 {
namespace {

bool readU16(std::span<const std::uint8_t> bytes, std::size_t offset,
             std::uint16_t& value) noexcept {
    if (offset > bytes.size() || bytes.size() - offset < 2U) return false;
    value = static_cast<std::uint16_t>(bytes[offset]) |
            static_cast<std::uint16_t>(bytes[offset + 1U] << 8U);
    return true;
}

bool readU32(std::span<const std::uint8_t> bytes, std::size_t offset,
             std::uint32_t& value) noexcept {
    if (offset > bytes.size() || bytes.size() - offset < 4U) return false;
    value = static_cast<std::uint32_t>(bytes[offset]) |
            (static_cast<std::uint32_t>(bytes[offset + 1U]) << 8U) |
            (static_cast<std::uint32_t>(bytes[offset + 2U]) << 16U) |
            (static_cast<std::uint32_t>(bytes[offset + 3U]) << 24U);
    return true;
}

} // namespace

bool decodePc98JpnFontBmp(std::span<const std::uint8_t> bmp,
                          Pc98GlyphAtlas& atlas,
                          std::string& error) {
    atlas.glyphs.clear();
    error.clear();
    const auto fail = [&atlas, &error](std::string message) {
        atlas.glyphs.clear();
        error = std::move(message);
        return false;
    };

    constexpr std::uint32_t expectedWidth = 2048U;
    constexpr std::uint32_t expectedHeight = 2048U;
    std::uint16_t planes{};
    std::uint16_t bitsPerPixel{};
    std::uint32_t fileSize{};
    std::uint32_t pixelOffset{};
    std::uint32_t dibSize{};
    std::uint32_t widthBits{};
    std::uint32_t heightBits{};
    std::uint32_t compression{};
    std::uint32_t imageSize{};
    std::uint32_t colorCount{};
    if (bmp.size() < 54U || bmp[0] != 'B' || bmp[1] != 'M' ||
        !readU32(bmp, 2U, fileSize) || !readU32(bmp, 10U, pixelOffset) ||
        !readU32(bmp, 14U, dibSize) || dibSize < 40U ||
        !readU32(bmp, 18U, widthBits) || !readU32(bmp, 22U, heightBits) ||
        !readU16(bmp, 26U, planes) || !readU16(bmp, 28U, bitsPerPixel) ||
        !readU32(bmp, 30U, compression) || !readU32(bmp, 34U, imageSize) ||
        !readU32(bmp, 46U, colorCount)) {
        return fail("PC-98 FONT.BMP has an invalid bitmap header");
    }
    const auto width = std::bit_cast<std::int32_t>(widthBits);
    const auto signedHeight = std::bit_cast<std::int32_t>(heightBits);
    if (width != static_cast<std::int32_t>(expectedWidth) ||
        (signedHeight != static_cast<std::int32_t>(expectedHeight) &&
         signedHeight != -static_cast<std::int32_t>(expectedHeight)) ||
        planes != 1U || bitsPerPixel != 1U || compression != 0U) {
        return fail("PC-98 FONT.BMP must be a 2048x2048 uncompressed 1-bit sheet");
    }

    const std::uint64_t absHeight = expectedHeight;
    const std::uint64_t rowStride =
        ((static_cast<std::uint64_t>(expectedWidth) + 31U) / 32U) * 4U;
    const std::uint64_t pixelBytes = rowStride * absHeight;
    const std::uint64_t paletteStart = 14ULL + dibSize;
    const std::uint64_t paletteEntries = colorCount == 0U ? 2U : colorCount;
    const std::uint64_t paletteEnd = paletteStart + paletteEntries * 4U;
    const std::uint64_t pixelEnd = static_cast<std::uint64_t>(pixelOffset) + pixelBytes;
    if ((colorCount != 0U && colorCount != 2U) ||
        paletteEnd > pixelOffset || pixelEnd > bmp.size() ||
        fileSize < pixelEnd || fileSize > bmp.size() ||
        (imageSize != 0U && imageSize < pixelBytes)) {
        return fail("PC-98 FONT.BMP has an incomplete palette or pixel plane");
    }

    std::array<std::uint32_t, 2> luminance{};
    for (std::size_t index = 0; index < 2U; ++index) {
        const auto offset = static_cast<std::size_t>(paletteStart + index * 4U);
        const auto blue = bmp[offset];
        const auto green = bmp[offset + 1U];
        const auto red = bmp[offset + 2U];
        luminance[index] = 299U * red + 587U * green + 114U * blue;
    }
    if (luminance[0] == luminance[1]) {
        return fail("PC-98 FONT.BMP palette does not distinguish glyph ink from paper");
    }
    const auto inkIndex = static_cast<std::uint8_t>(
        luminance[0] < luminance[1] ? 0U : 1U);
    const bool topDown = signedHeight < 0;

    auto extractGlyph = [&](std::uint32_t x, std::uint32_t y,
                            int glyphWidth, int glyphHeight) {
        Pc98GlyphBitmap glyph;
        glyph.width = glyphWidth;
        glyph.height = glyphHeight;
        glyph.coverage.resize(static_cast<std::size_t>(glyphWidth) *
                              static_cast<std::size_t>(glyphHeight));
        for (int gy = 0; gy < glyphHeight; ++gy) {
            const auto topY = y + static_cast<std::uint32_t>(gy);
            const auto storageY = topDown ? topY : expectedHeight - 1U - topY;
            const auto rowOffset = static_cast<std::size_t>(pixelOffset) +
                                   static_cast<std::size_t>(storageY * rowStride);
            for (int gx = 0; gx < glyphWidth; ++gx) {
                const auto px = x + static_cast<std::uint32_t>(gx);
                const auto packed = bmp[rowOffset + px / 8U];
                const auto colorIndex = static_cast<std::uint8_t>(
                    (packed >> (7U - (px & 7U))) & 1U);
                glyph.coverage[static_cast<std::size_t>(gy) *
                                   static_cast<std::size_t>(glyphWidth) +
                               static_cast<std::size_t>(gx)] =
                    colorIndex == inkIndex ? 255U : 0U;
            }
        }
        return glyph;
    };

    Pc98GlyphAtlas decoded;
    for (std::uint32_t code = 0x20U; code <= 0x7eU; ++code) {
        decoded.glyphs.emplace(
            kPc98AnkGlyphBase | code,
            extractGlyph(code * 8U, 0U, 8, 16));
    }
    for (std::uint32_t code = 0xa1U; code <= 0xdfU; ++code) {
        decoded.glyphs.emplace(
            kPc98KanaGlyphBase | code,
            extractGlyph(code * 8U, 0U, 8, 16));
    }
    // FONT.BMP follows the PC-98 character-generator dump layout rather than
    // a row-major JIS table. JIS ku (row) selects the horizontal 16-pixel
    // bank at x=(row-0x20)*16, while ten (cell) is stored directly on the
    // vertical axis at y=cell*16. In other words, the full-width grid is
    // intentionally transposed relative to the obvious JIS row/cell order.
    // This is visible in the retail atlas: hiragana row 0x24 occupies x=64
    // and runs vertically through cells 0x21..0x7e.
    for (std::uint32_t row = 0x21U; row <= 0x7eU; ++row) {
        for (std::uint32_t cell = 0x21U; cell <= 0x7eU; ++cell) {
            const auto key = static_cast<Pc98GlyphKey>((row << 8U) | cell);
            decoded.glyphs.emplace(
                key, extractGlyph((row - 0x20U) * 16U,
                                  cell * 16U, 16, 16));
        }
    }
    applyPc98OriginalQuoteGlyphs(decoded);
    atlas = std::move(decoded);
    return true;
}

bool loadPc98JpnFontBmpFile(std::string_view path,
                            Pc98GlyphAtlas& atlas,
                            std::string& error) {
    atlas.glyphs.clear();
    error.clear();
    std::ifstream input(std::string(path), std::ios::binary);
    if (!input) {
        error = "PC-98 font asset could not be opened: " + std::string(path);
        return false;
    }
    std::vector<std::uint8_t> bytes(
        (std::istreambuf_iterator<char>(input)), std::istreambuf_iterator<char>());
    if (input.bad()) {
        error = "PC-98 font asset could not be read: " + std::string(path);
        return false;
    }
    return decodePc98JpnFontBmp(bytes, atlas, error);
}

std::vector<std::uint8_t> pc98VtxFuchiMask(const Pc98GlyphBitmap& glyph) {
    // PTNNOT -> PTN8T/PTN16T. The 8086 code ANDs the inverted glyph
    // with its horizontal shifts, then ANDs three adjacent inverted rows.
    // In ink space this is a 3x3 OR, clipped to 8/16 pixels horizontally.
    // WRKBUF+1/+2 is copied back into PUTBUF for 18 rows. It starts at
    // glyph row zero (there is no visible row above the cell), while the
    // eighteenth row remains all-ones in the inverted buffer (no ink).
    if ((glyph.width != 8 && glyph.width != 16) || glyph.height != 16 ||
        glyph.coverage.size() != static_cast<std::size_t>(glyph.width * 16))
        return {};
    const auto width = glyph.width;
    std::vector<std::uint8_t> result(static_cast<std::size_t>(width * 18), 0);
    for (int y = 0; y <= 16; ++y) {
        for (int x = 0; x < width; ++x) {
            bool on = false;
            for (int sourceY = std::max(0, y - 1);
                 sourceY <= std::min(15, y + 1) && !on; ++sourceY) {
                for (int sourceX = std::max(0, x - 1);
                     sourceX <= std::min(width - 1, x + 1); ++sourceX) {
                    if (glyph.coverage[static_cast<std::size_t>(sourceY * width + sourceX)]) {
                        on = true;
                        break;
                    }
                }
            }
            result[static_cast<std::size_t>(y * width + x)] = on ? 1U : 0U;
        }
    }
    return result;
}

namespace {

bool decodePc98TextImpl(std::string_view shiftJis,
                        std::vector<Pc98TextToken>& output,
                        std::string& error,
                        bool applyTalkerQuoteRewrite) {
    output.clear();
    error.clear();
    for (std::size_t index = 0; index < shiftJis.size(); ++index) {
        const auto byte = static_cast<std::uint8_t>(shiftJis[index]);
        if (byte == '\r' || byte == '\n') {
            if (byte == '\r' && index + 1U < shiftJis.size() &&
                shiftJis[index + 1U] == '\n') {
                ++index;
            }
            output.push_back({0U, true});
            continue;
        }
        if (byte < 0x20U || byte == 0x7fU) {
            error = "unsupported control byte in PC-98 retail text";
            output.clear();
            return false;
        }
        if (byte >= 0xa1U && byte <= 0xdfU) {
            output.push_back({kPc98KanaGlyphBase | byte, false, byte, 0U, 1U});
            continue;
        }
        if (byte >= 0x81U && byte <= 0x9fU) {
            // Valid Shift-JIS lead byte. Convert its pair to a JIS X 0208
            // row/cell address, the addressing convention used by the PC-98
            // kanji character generator.
        } else if (byte >= 0xe0U && byte <= 0xefU) {
            // The retail PC-98 Japanese text range ends at lead EF. Bytes in
            // the later CP932 extension range are rejected below rather
            // than silently remapped to a different character.
        } else if (byte >= 0x20U && byte <= 0x7eU) {
            output.push_back({kPc98AnkGlyphBase | byte, false, byte, 0U, 1U});
            continue;
        } else {
            error = "invalid PC-98 Shift-JIS lead byte";
            output.clear();
            return false;
        }

        if (index + 1U >= shiftJis.size()) {
            error = "PC-98 Shift-JIS text ends inside a double-byte glyph";
            output.clear();
            return false;
        }
        auto trail = static_cast<std::uint8_t>(shiftJis[index + 1U]);
        if (trail < 0x40U || trail > 0xfcU || trail == 0x7fU) {
            error = "invalid PC-98 Shift-JIS trail byte";
            output.clear();
            return false;
        }

        // TALKER.ASM::TK2WDCHR normalizes these two source quote bytes
        // before selecting their PC-98 JIS glyph and before line-edge tests.
        if (applyTalkerQuoteRewrite) {
            if (byte == 0x81U && trail == 0x42U) trail = 0x44U;
            else if (byte == 0x81U && trail == 0x41U) trail = 0x43U;
        }

        int row = byte <= 0x9fU
                      ? (static_cast<int>(byte) - 0x81) * 2 + 0x21
                      : (static_cast<int>(byte) - 0xc1) * 2 + 0x21;
        int cell = 0;
        if (trail >= 0x9fU) {
            ++row;
            cell = static_cast<int>(trail) - 0x7e;
        } else {
            cell = static_cast<int>(trail) - (trail > 0x7eU ? 0x20 : 0x1f);
        }
        if (row > 0x7e || cell < 0x21 || cell > 0x7e) {
            error = "PC-98 Shift-JIS glyph is outside JIS X 0208";
            output.clear();
            return false;
        }
        output.push_back({static_cast<Pc98GlyphKey>((row << 8) | cell), false,
                          byte, trail, 2U});
        ++index;
    }
    return true;
}

} // namespace

bool decodePc98Text(std::string_view shiftJis,
                    std::vector<Pc98TextToken>& output,
                    std::string& error) {
    return decodePc98TextImpl(shiftJis, output, error, true);
}

bool layoutPc98TalkerText(std::string_view shiftJis, int maxByteColumns,
                          int maxLines, int initialByteColumn,
                          Pc98TalkerTextLayout& output,
                          std::string& error) {
    output = {};
    error.clear();
    if (maxByteColumns <= 0 || maxLines <= 0 || initialByteColumn < 0) {
        error = "PC-98 TALKER layout requires positive source bounds";
        return false;
    }

    std::vector<Pc98TextToken> tokens;
    if (!decodePc98Text(shiftJis, tokens, error)) return false;
    int column = initialByteColumn;
    int row = 0;
    const auto scroll = [&output, &column, &row, maxLines]() {
        output.glyphs.erase(
            std::remove_if(output.glyphs.begin(), output.glyphs.end(),
                [](const Pc98TextPlacement& placement) {
                    return placement.row == 0;
                }), output.glyphs.end());
        for (auto& placement : output.glyphs) --placement.row;
        row = maxLines - 1;
        column = 0;
        ++output.scrollCount;
    };
    const auto nextLine = [&]() {
        if (row + 1 < maxLines) {
            ++row;
            column = 0;
        } else {
            scroll();
        }
    };

    for (const auto& token : tokens) {
        if (token.lineBreak) {
            nextLine();
            continue;
        }
        const auto glyphColumns =
            pc98GlyphCellWidth(token.glyph, 16) / 8;
        if (glyphColumns == 1) {
            // TALKER.ASM::TK1CHR wraps when NOW_CLM >= MAX_CLM.
            if (column >= maxByteColumns) nextLine();
        } else {
            // TALKER.ASM::TK2WDCHR first tests NOW_CLM+1 < MAX_CLM.
            // At the final byte column, 8176h is shifted one column left;
            // 8144h/8143h are deliberately allowed to use the right edge.
            if (row >= maxLines) scroll();
            if (column + 1 >= maxByteColumns) {
                const bool closeQuote = token.sourceByteCount == 2U &&
                    token.sourceByte0 == 0x81U &&
                    token.sourceByte1 == 0x76U;
                const bool narrowPunctuation = token.sourceByteCount == 2U &&
                    token.sourceByte0 == 0x81U &&
                    (token.sourceByte1 == 0x44U || token.sourceByte1 == 0x43U);
                if (column <= maxByteColumns && closeQuote) {
                    --column;
                } else if (column <= maxByteColumns && narrowPunctuation) {
                    // The original draws these punctuation glyphs even when
                    // their second byte-column extends past MAX_CLM.
                } else {
                    nextLine();
                }
            }
        }
        output.glyphs.push_back({token, column, row});
        column += glyphColumns;
    }
    return true;
}

bool decodePc98VtxText(std::string_view shiftJis,
                       std::vector<Pc98TextToken>& output,
                       std::string& error) {
    output.clear();
    error.clear();
    for (std::size_t i = 0; i < shiftJis.size();) {
        const auto byte = static_cast<std::uint8_t>(shiftJis[i]);
        if (byte < 0x20U) break;
        if (byte == '@') {
            output.push_back({0U, true, byte, 0U, 1U});
            ++i;
            continue;
        }
        std::size_t length = ((byte >= 0x81U && byte <= 0x9fU) ||
                              (byte >= 0xe0U && byte <= 0xefU)) ? 2U : 1U;
        if (length == 2U && i + 1U >= shiftJis.size()) break;
        if (length == 2U && static_cast<std::uint8_t>(shiftJis[i + 1U]) < 0x20U) break;
        std::vector<Pc98TextToken> one;
        if (!decodePc98TextImpl(shiftJis.substr(i, length), one, error,
                                false)) {
            output.clear();
            return false;
        }
        output.insert(output.end(), one.begin(), one.end());
        i += length;
    }
    return true;
}

void applyPc98OriginalQuoteGlyphs(Pc98GlyphAtlas& atlas) {
    // VRTEXT.ASM J8175H/J8176H: two bytes of header followed by eight
    // vertical-byte columns for each half of the 16x16 bitmap.
    constexpr std::array<std::array<std::uint8_t, 2>, 16> openRows{{
        {0,0x7f},{0,0x60},{0,0x40},{0,0x40},{0,0x40},{0,0x40},{0,0x40},{0,0x40},
        {0,0},{0,0},{0,0},{0,0},{0,0},{0,0},{0,0},{0,0}}};
    constexpr std::array<std::array<std::uint8_t, 2>, 16> closeRows{{
        {0,0},{0,0},{0,0},{0,0},{0,0},{0,0},{0,0},{0,0},
        {0,0x10},{0,0x10},{0,0x10},{0,0x10},{0,0x10},{0,0x30},{0,0xf0},{0x0f,0xf0}}};
    const auto install = [&atlas](Pc98GlyphKey key,
                                  const std::array<std::array<std::uint8_t, 2>, 16>& rows) {
        Pc98GlyphBitmap glyph{16, 16, std::vector<std::uint8_t>(256U, 0U)};
        for (std::size_t y = 0; y < rows.size(); ++y) {
            for (std::size_t byte = 0; byte < 2U; ++byte) {
                for (std::size_t bit = 0; bit < 8U; ++bit) {
                    if ((rows[y][byte] & (0x80U >> bit)) != 0U)
                        glyph.coverage[y * 16U + byte * 8U + bit] = 255U;
                }
            }
        }
        atlas.glyphs[key] = std::move(glyph);
    };
    install(0x2156U, openRows);
    install(0x2157U, closeRows);
}

int pc98GlyphCellWidth(Pc98GlyphKey glyph,
                       int fullWidthCellWidth) noexcept {
    const auto bank = glyph & 0xffff0000U;
    if (bank == kPc98AnkGlyphBase || bank == kPc98KanaGlyphBase) {
        return std::max(1, fullWidthCellWidth / 2);
    }
    return fullWidthCellWidth;
}

std::string formatPc98FullWidthDecimal(std::int32_t value,
                                       bool goldSuffix) {
    const auto ascii = std::to_string(value);
    std::string result;
    result.reserve(ascii.size() * 2U + (goldSuffix ? 2U : 0U));
    for (const auto byte : ascii) {
        if (byte >= '0' && byte <= '9') {
            result.push_back(static_cast<char>(0x82));
            result.push_back(static_cast<char>(0x4f + (byte - '0')));
        } else if (byte == '-') {
            result.push_back(static_cast<char>(0x81));
            result.push_back(static_cast<char>(0x7c));
        }
    }
    if (goldSuffix) {
        result.push_back(static_cast<char>(0x82));
        result.push_back(static_cast<char>(0x66));
    }
    return result;
}

} // namespace pm2
