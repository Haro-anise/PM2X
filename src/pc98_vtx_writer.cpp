#include "pm2/pc98_vtx_writer.hpp"

#include "pm2/pc98_video_state.hpp"

#include <algorithm>
#include <cstdint>
#include <limits>
#include <map>
#include <utility>
#include <vector>

namespace pm2 {
namespace {

struct PreparedGlyph {
    const Pc98GlyphBitmap* bitmap{};
    std::vector<std::uint8_t> fuchi;
    int width{};
    int height{};
};

struct RasterOp {
    enum class Kind : std::uint8_t { Glyph, Scroll } kind{Kind::Glyph};
    std::size_t glyphIndex{};
    std::int64_t x{};
    std::int64_t y{};
};

bool vtxLeadByte(std::uint8_t byte) noexcept {
    return (byte >= 0x81U && byte <= 0x9fU) ||
           (byte >= 0xe0U && byte <= 0xefU);
}

bool knownMode(Pc98VtxWriteMode mode) {
    return mode == Pc98VtxWriteMode::Pset || mode == Pc98VtxWriteMode::Or ||
           mode == Pc98VtxWriteMode::Fuchi;
}

bool validStyle(const Pc98VtxWriteStyle& style, std::string& error) {
    if (style.sizeMode < 0 || style.sizeMode > 3 || style.colorIndex > 15U ||
        !knownMode(style.mode)) {
        error = "PC-98 VTX size, color, or mode is invalid";
        return false;
    }
    return true;
}

int scaledWidth(int sourceWidth, int sizeMode) {
    return sizeMode == 1 ? sourceWidth * 2 : sourceWidth;
}

int scaledHeight(int sourceHeight, int sizeMode) {
    switch (sizeMode) {
    case 0: return sourceHeight;
    case 1: return sourceHeight * 2;
    case 2: return sourceHeight + sourceHeight / 2;
    case 3: return sourceHeight * 2;
    default: return 0;
    }
}

int sourceXFor(int dx, int sizeMode) {
    return sizeMode == 1 ? dx / 2 : dx;
}

template <typename Read>
bool scaledSourceRow(int dy, int sizeMode, int sourceHeight, Read&& read) {
    switch (sizeMode) {
    case 0: return read(dy);
    case 1:
    case 3: return read(dy / 2);
    case 2: {
        if (dy < 0 || dy >= sourceHeight + sourceHeight / 2) return false;
        const int row = (dy / 3) * 2;
        if (dy % 3 == 0) return row < sourceHeight && read(row);
        if (dy % 3 == 2) return row + 1 < sourceHeight && read(row + 1);
        return (row < sourceHeight && read(row)) ||
               (row + 1 < sourceHeight && read(row + 1));
    }
    default: return false;
    }
}

bool prepareGlyphs(const Pc98GlyphAtlas& atlas,
                   const std::vector<Pc98TextToken>& tokens,
                   const Pc98VtxWriteStyle& style,
                   std::vector<PreparedGlyph>& glyphs,
                   std::string& error) {
    glyphs.clear();
    for (const auto& token : tokens) {
        if (token.lineBreak) continue;
        const auto found = atlas.glyphs.find(token.glyph);
        if (found == atlas.glyphs.end()) {
            error = "PC-98 VTX glyph is missing from the loaded atlas";
            return false;
        }
        const auto& bitmap = found->second;
        if (bitmap.width <= 0 || bitmap.width > 128 || bitmap.height <= 0 ||
            bitmap.height > 128 || bitmap.coverage.size() !=
                static_cast<std::size_t>(bitmap.width) *
                    static_cast<std::size_t>(bitmap.height)) {
            error = "PC-98 VTX glyph bitmap is invalid";
            return false;
        }
        if (style.mode == Pc98VtxWriteMode::Fuchi &&
            ((bitmap.width != 8 && bitmap.width != 16) || bitmap.height != 16)) {
            error = "PC-98 VTX fuchi requires an 8x16 or 16x16 source glyph";
            return false;
        }
        PreparedGlyph prepared;
        prepared.bitmap = &bitmap;
        prepared.width = scaledWidth(bitmap.width, style.sizeMode);
        prepared.height = scaledHeight(bitmap.height, style.sizeMode);
        if (style.mode == Pc98VtxWriteMode::Fuchi) {
            prepared.fuchi = pc98VtxFuchiMask(bitmap);
            if (prepared.fuchi.size() !=
                static_cast<std::size_t>(bitmap.width) * 18U) {
                error = "PC-98 VTX fuchi mask could not be generated";
                return false;
            }
        }
        glyphs.push_back(std::move(prepared));
    }
    return true;
}

bool validTarget(const RetailBackgroundState& target) {
    if (target.width <= 0 || target.height <= 0) return false;
    const auto count = static_cast<std::size_t>(target.width) *
                       static_cast<std::size_t>(target.height);
    return target.indexedPixels.size() == count && target.alpha.size() == count;
}

bool validClip(const Pc98VtxLayout& layout, std::string& error) {
    if (layout.clip.widthBytes == 0U || layout.clip.height == 0U ||
        layout.lineStepScanlines <= 0 || layout.backgroundStyle < 0 ||
        layout.backgroundStyle > 2) {
        error = "PC-98 VTX clip or line layout is invalid";
        return false;
    }
    const auto right = static_cast<std::uint64_t>(layout.clip.x.value) +
                       layout.clip.widthBytes;
    const auto bottom = static_cast<std::uint64_t>(layout.clip.y) +
                        layout.clip.height;
    if (right > std::numeric_limits<std::uint32_t>::max() ||
        bottom > std::numeric_limits<std::uint32_t>::max()) {
        error = "PC-98 VTX clip geometry overflows its source coordinates";
        return false;
    }
    return true;
}

bool planVisible(const Pc98GlyphAtlas& atlas, std::string_view text,
                 const Pc98VtxWriteStyle& style, const Pc98VtxLayout& layout,
                 int targetWidth, int targetHeight,
                 std::vector<PreparedGlyph>& glyphs,
                 std::vector<RasterOp>& operations,
                 Pc98VtxRasterResult& result) {
    if (!validStyle(style, result.diagnostic) ||
        !validClip(layout, result.diagnostic)) return false;
    std::vector<Pc98TextToken> tokens;
    // TK2WDCHR substitutes 8141/8142 with 8143/8144 before character
    // generator lookup. Apply this only for WID_TEXT_PRINT, never the direct
    // PICTUER/VTX text path (which does not pass through TALKER).
    std::string normalizedText;
    if (layout.applyTalkerPunctuation) {
        normalizedText.assign(text);
        for (std::size_t i = 0; i < normalizedText.size();) {
            const auto lead = static_cast<std::uint8_t>(normalizedText[i]);
            if (!vtxLeadByte(lead) || i + 1U >= normalizedText.size()) {
                ++i;
                continue;
            }
            if (lead == 0x81U) {
                auto& second = normalizedText[i + 1U];
                const auto tail = static_cast<std::uint8_t>(second);
                if (tail == 0x41U || tail == 0x42U)
                    second = static_cast<char>(tail + 2U);
            }
            i += 2U; // Never interpret a trail byte as a new SJIS lead.
        }
        text = normalizedText;
    }
    if (layout.applyTalkerPunctuation) {
        // TKTPRN passes each character individually to VTXPOR. A lone '@'
        // or control byte produces no ink but TK1CHR still advances a cell.
        for (std::size_t i = 0; i < text.size() && text[i] != '\0';) {
            const auto c = static_cast<std::uint8_t>(text[i]);
            if (c == '@' || c < 0x20) {
                tokens.push_back({0U, true, c, 0U, 1U});
                ++i;
                continue;
            }
            const auto count = vtxLeadByte(c) && i + 1 < text.size() ? 2U : 1U;
            std::vector<Pc98TextToken> one;
            if (!decodePc98VtxText(text.substr(i,count), one, result.diagnostic)) return false;
            tokens.insert(tokens.end(),one.begin(),one.end());
            i += count;
        }
    } else if (!decodePc98VtxText(text, tokens, result.diagnostic)) return false;
    if (!prepareGlyphs(atlas, tokens, style, glyphs, result.diagnostic)) return false;

    const auto clipLeft = std::min<std::int64_t>(
        targetWidth, static_cast<std::int64_t>(layout.clip.x.value) * 8);
    const auto clipRight = std::min<std::int64_t>(
        targetWidth, (static_cast<std::int64_t>(layout.clip.x.value) +
                      layout.clip.widthBytes) * 8);
    const auto clipTop = std::min<std::int64_t>(targetHeight, layout.clip.y);
    const auto clipBottom = std::min<std::int64_t>(
        targetHeight, static_cast<std::int64_t>(layout.clip.y) +
                      layout.clip.height);
    const auto initialLeft = static_cast<std::int64_t>(layout.clip.x.value) * 8;
    auto cursorX = layout.applyTalkerPunctuation
        ? static_cast<std::int64_t>(layout.cursorXBytes) * 8
        : std::clamp(static_cast<std::int64_t>(layout.cursorXBytes) * 8, clipLeft, clipRight);
    auto cursorY = static_cast<std::int64_t>(layout.cursorY);
    const auto lineOrigin = static_cast<std::int64_t>(
        layout.lineOriginXBytes) * 8;
    const auto logicalRight = layout.maxByteColumns > 0
        ? lineOrigin + static_cast<std::int64_t>(layout.maxByteColumns) * 8 : clipRight;
    const auto logicalBottom = layout.maxLines > 0
        ? clipTop + static_cast<std::int64_t>(layout.maxLines) * layout.lineStepScanlines : clipBottom;
    std::size_t glyphIndex = 0U;
    int scrollRows = 0;
    operations.clear();
    for (const auto& token : tokens) {
        const bool silent = token.lineBreak && layout.applyTalkerPunctuation;
        if (token.lineBreak && !silent) {
            cursorX = lineOrigin;
            cursorY += token.sourceByte0 == static_cast<std::uint8_t>('@')
                ? scaledHeight(16, style.sizeMode)
                : layout.lineStepScanlines;
            continue;
        }
        const auto glyphWidth = silent ? scaledWidth(8, style.sizeMode) : glyphs[glyphIndex].width;
        const auto glyphHeight = silent ? scaledHeight(16, style.sizeMode) : glyphs[glyphIndex].height;
        // TK1CHR/TK2WDCHR test NOW_LIN first. A pending explicit LF
        // at the bottom scrolls once and resets the byte column.
        if (layout.applyTalkerPunctuation && layout.wrapAndScroll && cursorY >= logicalBottom) {
            operations.push_back({RasterOp::Kind::Scroll, 0U, 0, layout.lineStepScanlines});
            cursorY = logicalBottom - layout.lineStepScanlines;
            cursorX = lineOrigin;
            ++scrollRows;
        }
        if (layout.wrapAndScroll && cursorX + glyphWidth > logicalRight) {
            // TK2WDCHR keeps 8143/8144 on this line and draws 8176 one
            // byte-column to the left at the final column. The general
            // full-width wrapping rule must not eat those source exceptions.
            const bool sourceKanji = token.sourceByteCount == 2U &&
                                     token.sourceByte0 == 0x81U;
            const bool hangingQuote = layout.applyTalkerPunctuation &&
                sourceKanji && token.sourceByte1 == 0x76U;
            const bool hangingPunctuation = layout.applyTalkerPunctuation &&
                sourceKanji && (token.sourceByte1 == 0x43U ||
                                token.sourceByte1 == 0x44U);
            if (hangingQuote && cursorX < logicalRight && cursorX >= lineOrigin + 8)
                cursorX -= 8;
            else if (!hangingPunctuation || cursorX >= logicalRight) {
                cursorX = lineOrigin;
                cursorY += layout.lineStepScanlines;
            }
        }
        int localScrolls = 0;
        while (layout.wrapAndScroll && clipBottom > clipTop &&
               (layout.maxLines > 0 ? cursorY >= logicalBottom : cursorY + glyphHeight > clipBottom)) {
            if (++localScrolls > targetHeight + 1 ||
                scrollRows > std::numeric_limits<int>::max() - 1) {
                result.diagnostic = "PC-98 VTX scroll count exceeds the target";
                return false;
            }
            operations.push_back({RasterOp::Kind::Scroll, 0U, 0,
                                  layout.lineStepScanlines});
            cursorY -= layout.lineStepScanlines;
            ++scrollRows;
        }
        if (cursorX < std::numeric_limits<int>::min() ||
            cursorX > std::numeric_limits<int>::max() ||
            cursorY < std::numeric_limits<int>::min() ||
            cursorY > std::numeric_limits<int>::max()) {
            result.diagnostic = "PC-98 VTX cursor exceeds host coordinates";
            return false;
        }
        if (!silent) {
            operations.push_back({RasterOp::Kind::Glyph, glyphIndex, cursorX, cursorY});
            ++glyphIndex;
        }
        cursorX += glyphWidth;
    }
    if (cursorX < std::numeric_limits<int>::min() ||
        cursorX > std::numeric_limits<int>::max() ||
        cursorY < std::numeric_limits<int>::min() ||
        cursorY > std::numeric_limits<int>::max()) {
        result.diagnostic = "PC-98 VTX cursor exceeds host coordinates";
        return false;
    }
    (void)initialLeft;
    // TALKER.ASM::TKTLF compares NOW_LIN with MAX_LIN *before* advancing.
    // Once the cursor is already past the last visible text row, an explicit
    // TXLF scrolls immediately and leaves the cursor on that last row.
    // Previously an empty-line TXLF only increased cursorY and postponed the
    // scroll until a later glyph; successive TXLFs could walk off-screen.
    if (layout.advanceLine) {
        if (layout.wrapAndScroll && cursorY >= logicalBottom) {
            operations.push_back({RasterOp::Kind::Scroll, 0U, 0,
                                  layout.lineStepScanlines});
            cursorY -= layout.lineStepScanlines;
            ++scrollRows;
        } else {
            cursorY += layout.lineStepScanlines;
        }
    }
    result.cursorXBytes = static_cast<int>((cursorX + 7) / 8);
    result.cursorY = static_cast<int>(cursorY);
    result.glyphsDrawn = static_cast<int>(glyphIndex);
    result.scrolledRows = scrollRows;
    return true;
}

template <typename PixelRead, typename PixelWrite>
void scrollRows(PixelRead&& read, PixelWrite&& write,
                std::int64_t left, std::int64_t top,
                std::int64_t right, std::int64_t bottom,
                int step, int backgroundStyle) {
    if (right <= left || bottom <= top || step <= 0) return;
    step = static_cast<int>(std::min<std::int64_t>(step, bottom - top));
    for (auto y = top; y < bottom - step; ++y)
        for (auto x = left; x < right; ++x)
            write(x, y, read(x, y + step));
    for (auto y = bottom - step; y < bottom; ++y) {
        for (auto x = left; x < right; ++x) {
            const auto color = backgroundStyle == 0
                ? static_cast<std::uint8_t>(((x - left + y - top) & 1) == 0 ? 4 : 0)
                : static_cast<std::uint8_t>(backgroundStyle == 1 ? 0 : 1);
            write(x, y, color);
        }
    }
}

template <typename PixelWrite>
void drawGlyph(PixelWrite&& write, const PreparedGlyph& prepared,
               std::int64_t originX, std::int64_t originY,
               const Pc98VtxWriteStyle& style,
               std::int64_t clipLeft, std::int64_t clipTop,
               std::int64_t clipRight, std::int64_t clipBottom) {
    const auto put = [&](std::int64_t x, std::int64_t y, std::uint8_t color) {
        if (x >= clipLeft && x < clipRight && y >= clipTop && y < clipBottom)
            write(x, y, color);
    };
    const auto& glyph = *prepared.bitmap;
    if (style.mode == Pc98VtxWriteMode::Pset) {
        for (int dy = 0; dy < prepared.height; ++dy)
            for (int dx = 0; dx < prepared.width; ++dx)
                put(originX + dx, originY + dy, 15U);
    } else if (style.mode == Pc98VtxWriteMode::Fuchi) {
        const int maskHeight = prepared.height + 2;
        for (int dy = 0; dy < maskHeight; ++dy) {
            for (int dx = 0; dx < prepared.width; ++dx) {
                const int sourceX = sourceXFor(dx, style.sizeMode);
                const bool on = scaledSourceRow(dy, style.sizeMode, glyph.height,
                    [&](int sourceY) {
                        return sourceY >= 0 && sourceY < 18 &&
                            prepared.fuchi[static_cast<std::size_t>(
                                sourceY * glyph.width + sourceX)] != 0U;
                    });
                if (on) put(originX + dx, originY + dy, 0U);
            }
        }
    }
    for (int dy = 0; dy < prepared.height; ++dy) {
        const int sourceXRow = dy;
        for (int dx = 0; dx < prepared.width; ++dx) {
            const int sourceX = sourceXFor(dx, style.sizeMode);
            const bool on = scaledSourceRow(sourceXRow, style.sizeMode, glyph.height,
                [&](int sourceY) {
                    if (sourceY < 0 || sourceY >= glyph.height) return false;
                    const auto at = static_cast<std::size_t>(sourceY) *
                                        static_cast<std::size_t>(glyph.width) +
                                    static_cast<std::size_t>(sourceX);
                    bool ink = glyph.coverage[at] != 0U;
                    if (style.mode != Pc98VtxWriteMode::Fuchi &&
                        style.thickenSmall && style.sizeMode == 0 &&
                        sourceX + 1 < glyph.width) {
                        ink = ink || glyph.coverage[at + 1U] != 0U;
                    }
                    return ink;
                });
            if (on) put(originX + dx, originY + dy, style.colorIndex);
        }
    }
}

template <typename PixelRead, typename PixelWrite>
Pc98VtxRasterResult rasterizeVisibleImpl(
    const Pc98GlyphAtlas& atlas, std::string_view text,
    const Pc98VtxWriteStyle& style, const Pc98VtxLayout& layout,
    int targetWidth, int targetHeight, PixelRead&& read, PixelWrite&& write,
    bool targetValid) {
    Pc98VtxRasterResult result;
    result.cursorXBytes = layout.cursorXBytes;
    result.cursorY = layout.cursorY;
    if (!targetValid) {
        result.diagnostic = "PC-98 VTX raster target is invalid";
        return result;
    }
    std::vector<PreparedGlyph> glyphs;
    std::vector<RasterOp> operations;
    if (!planVisible(atlas, text, style, layout, targetWidth, targetHeight,
                     glyphs, operations, result)) return result;
    const auto clipLeft = std::min<std::int64_t>(
        targetWidth, static_cast<std::int64_t>(layout.clip.x.value) * 8);
    const auto clipRight = std::min<std::int64_t>(
        targetWidth, (static_cast<std::int64_t>(layout.clip.x.value) +
                      layout.clip.widthBytes) * 8);
    const auto clipTop = std::min<std::int64_t>(targetHeight, layout.clip.y);
    const auto clipBottom = std::min<std::int64_t>(
        targetHeight, static_cast<std::int64_t>(layout.clip.y) +
                      layout.clip.height);
    for (const auto& operation : operations) {
        if (operation.kind == RasterOp::Kind::Scroll) {
            scrollRows(read, write, clipLeft, clipTop, clipRight, clipBottom,
                       static_cast<int>(operation.y), layout.backgroundStyle);
        } else {
            drawGlyph(write, glyphs[operation.glyphIndex], operation.x,
                      operation.y, style, clipLeft, clipTop, clipRight,
                      clipBottom);
        }
    }
    result.success = true;
    return result;
}

bool decodeMonochromeLine(std::string_view line, bool allowTrailingEditorByte,
                          std::vector<Pc98TextToken>& tokens,
                          std::string& error) {
    tokens.clear();
    error.clear();
    std::size_t begin = 0U;
    while (begin <= line.size()) {
        const auto end = line.find_first_of("\r\n", begin);
        const auto part = line.substr(begin, end == std::string_view::npos
            ? line.size() - begin : end - begin);
        std::vector<Pc98TextToken> lineTokens;
        std::string lineError;
        std::size_t incompleteLead = std::string_view::npos;
        for (std::size_t i = 0; i < part.size();) {
            const auto byte = static_cast<std::uint8_t>(part[i]);
            if (byte < 0x20U) break;
            if (byte == static_cast<std::uint8_t>('@')) {
                ++i;
                continue;
            }
            if (vtxLeadByte(byte)) {
                if (i + 1U >= part.size() ||
                    static_cast<std::uint8_t>(part[i + 1U]) < 0x20U) {
                    incompleteLead = i;
                    break;
                }
                i += 2U;
            } else {
                ++i;
            }
        }
        auto parsedPart = part;
        if (incompleteLead != std::string_view::npos) {
            if (!allowTrailingEditorByte || incompleteLead + 1U != part.size()) {
                error = "PC-98 Shift-JIS text ends inside a double-byte glyph";
                return false;
            }
            parsedPart = part.substr(0, incompleteLead);
        }
        const bool valid = decodePc98VtxText(parsedPart, lineTokens, lineError);
        if (!valid) {
            error = std::move(lineError);
            return false;
        }
        for (auto& token : lineTokens) {
            if (!token.lineBreak && token.sourceByteCount == 1U &&
                token.sourceByte0 == static_cast<std::uint8_t>('@')) {
                token.glyph = 0U;
                token.lineBreak = true;
            }
        }
        tokens.insert(tokens.end(), lineTokens.begin(), lineTokens.end());
        if (end == std::string_view::npos) break;
        tokens.push_back({0U, true, static_cast<std::uint8_t>(line[end]), 0U, 1U});
        begin = end + 1U;
        if (line[end] == '\r' && begin < line.size() && line[begin] == '\n')
            ++begin;
    }
    return true;
}

} // namespace

Pc98VtxRasterResult Pc98VtxWriter::rasterizeVisible(
    RetailBackgroundState& target, const Pc98GlyphAtlas& atlas,
    std::string_view text, const Pc98VtxWriteStyle& style,
    const Pc98VtxLayout& layout) {
    auto read = [&](std::int64_t x, std::int64_t y) {
        const auto at = static_cast<std::size_t>(y) *
                            static_cast<std::size_t>(target.width) +
                        static_cast<std::size_t>(x);
        return target.indexedPixels[at];
    };
    auto write = [&](std::int64_t x, std::int64_t y, std::uint8_t color) {
        const auto at = static_cast<std::size_t>(y) *
                            static_cast<std::size_t>(target.width) +
                        static_cast<std::size_t>(x);
        target.indexedPixels[at] = color;
        target.alpha[at] = 255U;
    };
    return rasterizeVisibleImpl(atlas, text, style, layout, target.width,
                                target.height, read, write, validTarget(target));
}

Pc98VtxRasterResult Pc98VtxWriter::rasterizeVisible(
    Pc98IndexedSurface& target, const Pc98GlyphAtlas& atlas,
    std::string_view text, const Pc98VtxWriteStyle& style,
    const Pc98VtxLayout& layout) {
    auto read = [&](std::int64_t x, std::int64_t y) {
        return target.pixelAt(Pc98PixelX{static_cast<std::uint32_t>(x)},
                              static_cast<std::uint32_t>(y));
    };
    auto write = [&](std::int64_t x, std::int64_t y, std::uint8_t color) {
        target.setPixel(Pc98PixelX{static_cast<std::uint32_t>(x)},
                        static_cast<std::uint32_t>(y), color);
    };
    return rasterizeVisibleImpl(atlas, text, style, layout,
        static_cast<int>(target.width()), static_cast<int>(target.height()),
        read, write, target.width() > 0U && target.height() > 0U);
}

Pc98VtxRasterResult Pc98VtxWriter::rasterizeVisible(
    std::span<std::uint8_t> indexedPixels,
    std::span<std::uint8_t> alpha, int width, int height,
    const Pc98GlyphAtlas& atlas, std::string_view text,
    const Pc98VtxWriteStyle& style, const Pc98VtxLayout& layout) {
    const auto valid = width > 0 && height > 0 &&
        indexedPixels.size() == static_cast<std::size_t>(width) *
                                    static_cast<std::size_t>(height) &&
        alpha.size() == indexedPixels.size();
    auto read = [&](std::int64_t x, std::int64_t y) {
        const auto at = static_cast<std::size_t>(y) *
                            static_cast<std::size_t>(width) +
                        static_cast<std::size_t>(x);
        return indexedPixels[at];
    };
    auto write = [&](std::int64_t x, std::int64_t y, std::uint8_t color) {
        const auto at = static_cast<std::size_t>(y) *
                            static_cast<std::size_t>(width) +
                        static_cast<std::size_t>(x);
        indexedPixels[at] = color;
        alpha[at] = 255U;
    };
    return rasterizeVisibleImpl(atlas, text, style, layout, width, height,
                                read, write, valid);
}

Pc98VtxRasterResult Pc98VtxWriter::rasterizeMonochromeLine(
    VideoRamView destination, int widthPixels, int height,
    const Pc98GlyphAtlas& atlas, std::string_view line, int startXBytes,
    int startY, const Pc98VtxWriteStyle& style,
    bool allowTrailingEditorByte, int lineStepScanlines,
    bool initializeWhiteBackground) {
    Pc98VtxRasterResult result;
    result.cursorXBytes = startXBytes;
    result.cursorY = startY;
    if (widthPixels <= 0 || (widthPixels & 7) != 0 || height <= 0 ||
        startXBytes < 0 || startY < 0 || lineStepScanlines <= 0 ||
        static_cast<std::uint32_t>(widthPixels / 8) >
            destination.strideBytes()) {
        result.diagnostic = "PC-98 one-plane VTX target geometry is invalid";
        return result;
    }
    if (!validStyle(style, result.diagnostic)) return result;
    if (style.colorIndex != 0U && style.colorIndex != 15U) {
        result.diagnostic = "PC-98 one-plane VTX color must be palette zero or fifteen";
        return result;
    }
    std::vector<Pc98TextToken> tokens;
    if (!decodeMonochromeLine(line, allowTrailingEditorByte, tokens,
                              result.diagnostic)) return result;
    std::vector<PreparedGlyph> glyphs;
    if (!prepareGlyphs(atlas, tokens, style, glyphs, result.diagnostic))
        return result;

    std::vector<RasterOp> operations;
    auto cursorX = static_cast<std::int64_t>(startXBytes) * 8;
    auto cursorY = static_cast<std::int64_t>(startY);
    const auto lineOrigin = cursorX;
    std::size_t glyphIndex = 0U;
    for (const auto& token : tokens) {
        if (token.lineBreak) {
            if (token.sourceByte0 == static_cast<std::uint8_t>('@')) {
                // ARA005 is fed through PRNTEXT, which calls VRTEXT once per
                // source character. VRTEXT's temporary @ row advance ends
                // with that call; PRNTEXT then advances its own cursor by
                // the one-byte ANK width on the same parent row.
                cursorX += 8;
                continue;
            }
            cursorX = lineOrigin;
            cursorY += lineStepScanlines;
            continue;
        }
        const auto& prepared = glyphs[glyphIndex];
        if (cursorX < 0 || cursorY < 0 ||
            cursorX > std::numeric_limits<int>::max() - prepared.width ||
            cursorY + prepared.height > height ||
            (style.mode == Pc98VtxWriteMode::Fuchi &&
             cursorY + prepared.height + 2 > height)) {
            result.diagnostic = "PC-98 one-plane VTX glyph exceeds ARA bounds";
            return result;
        }
        operations.push_back({RasterOp::Kind::Glyph, glyphIndex,
                              cursorX, cursorY});
        cursorX += prepared.width;
        ++glyphIndex;
    }

    // Key the staged writes by their logical byte offset through the view.
    // A glyph may advance beyond the nominal pitch, where (row, pitch) and
    // (row + 1, 0) address the same original VRAM byte.
    std::map<std::uint64_t, std::uint8_t> packedBytes;
    if (initializeWhiteBackground) {
        try {
            for (int y = 0; y < height; ++y) {
                for (int byteX = 0; byteX < widthPixels / 8; ++byteX) {
                    (void)destination.byteOffset(
                        static_cast<std::uint32_t>(byteX),
                        static_cast<std::uint32_t>(y));
                    (void)destination.read(static_cast<std::uint32_t>(byteX),
                                           static_cast<std::uint32_t>(y));
                    const auto key = static_cast<std::uint64_t>(y) *
                                         destination.strideBytes() +
                                     static_cast<std::uint32_t>(byteX);
                    packedBytes.emplace(key, 0xffU);
                }
            }
        } catch (const std::exception&) {
            result.diagnostic = "PC-98 one-plane VTX backing allocation is too small";
            return result;
        }
    }
    bool validWrites = true;
    std::string boundsError;
    const auto put = [&](std::int64_t x, std::int64_t y, bool value) {
        if (x < 0 || y < 0 || y >= height ||
            x / 8 > std::numeric_limits<std::uint32_t>::max()) {
            validWrites = false;
            boundsError = "PC-98 one-plane VTX write exceeds ARA bounds";
            return;
        }
        const int byteX = static_cast<int>(x / 8);
        const int rowY = static_cast<int>(y);
        const auto key = static_cast<std::uint64_t>(rowY) *
                             destination.strideBytes() +
                         static_cast<std::uint32_t>(byteX);
        auto found = packedBytes.find(key);
        if (found == packedBytes.end()) {
            try {
                const auto canonicalY = key / destination.strideBytes();
                const auto canonicalX = key % destination.strideBytes();
                if (canonicalY > std::numeric_limits<std::uint32_t>::max()) {
                    throw std::out_of_range("PC-98 one-plane VTX row overflow");
                }
                (void)destination.byteOffset(
                    static_cast<std::uint32_t>(canonicalX),
                    static_cast<std::uint32_t>(canonicalY));
                found = packedBytes.emplace(key, destination.read(
                    static_cast<std::uint32_t>(canonicalX),
                    static_cast<std::uint32_t>(canonicalY))).first;
            } catch (const std::exception&) {
                validWrites = false;
                boundsError = "PC-98 one-plane VTX backing allocation is too small";
                return;
            }
        }
        const auto bit = static_cast<std::uint8_t>(0x80U >> (x & 7));
        found->second = value
            ? static_cast<std::uint8_t>(found->second | bit)
            : static_cast<std::uint8_t>(found->second &
                                        static_cast<std::uint8_t>(~bit));
    };
    const auto putClipped = [&](std::int64_t x, std::int64_t y, bool value) {
        if (x >= 0 && y >= 0 && y < height)
            put(x, y, value);
    };
    const auto drawMono = [&](const PreparedGlyph& prepared,
                              std::int64_t originX, std::int64_t originY) {
        const auto& glyph = *prepared.bitmap;
        if (style.mode == Pc98VtxWriteMode::Pset) {
            for (int dy = 0; dy < prepared.height; ++dy)
                for (int dx = 0; dx < prepared.width; ++dx)
                    putClipped(originX + dx, originY + dy, true);
        } else if (style.mode == Pc98VtxWriteMode::Fuchi) {
            for (int dy = 0; dy < prepared.height + 2; ++dy) {
                for (int dx = 0; dx < prepared.width; ++dx) {
                    const int sourceX = sourceXFor(dx, style.sizeMode);
                    const bool on = scaledSourceRow(dy, style.sizeMode, glyph.height,
                        [&](int sourceY) {
                            return sourceY >= 0 && sourceY < 18 &&
                                prepared.fuchi[static_cast<std::size_t>(
                                    sourceY * glyph.width + sourceX)] != 0U;
                        });
                    if (on) putClipped(originX + dx, originY + dy, false);
                }
            }
        }
        for (int dy = 0; dy < prepared.height; ++dy) {
            for (int dx = 0; dx < prepared.width; ++dx) {
                const int sourceX = sourceXFor(dx, style.sizeMode);
                const bool ink = scaledSourceRow(dy, style.sizeMode, glyph.height,
                    [&](int sourceY) {
                        if (sourceY < 0 || sourceY >= glyph.height) return false;
                        const auto at = static_cast<std::size_t>(sourceY) *
                                            static_cast<std::size_t>(glyph.width) +
                                        static_cast<std::size_t>(sourceX);
                        bool on = glyph.coverage[at] != 0U;
                        if (style.mode != Pc98VtxWriteMode::Fuchi &&
                            style.thickenSmall && style.sizeMode == 0 &&
                            sourceX + 1 < glyph.width)
                            on = on || glyph.coverage[at + 1U] != 0U;
                        return on;
                    });
                if (ink) putClipped(originX + dx, originY + dy,
                                    style.colorIndex != 0U);
            }
        }
    };
    for (const auto& operation : operations) {
        drawMono(glyphs[operation.glyphIndex], operation.x, operation.y);
        if (!validWrites) {
            result.diagnostic = std::move(boundsError);
            return result;
        }
    }
    for (const auto& [key, value] : packedBytes) {
        const auto canonicalY = key / destination.strideBytes();
        const auto canonicalX = key % destination.strideBytes();
        destination.write(static_cast<std::uint32_t>(canonicalX),
                          static_cast<std::uint32_t>(canonicalY), value);
    }
    result.success = true;
    result.cursorXBytes = static_cast<int>((cursorX + 7) / 8);
    result.cursorY = static_cast<int>(cursorY);
    result.glyphsDrawn = static_cast<int>(glyphIndex);
    return result;
}

} // namespace pm2
