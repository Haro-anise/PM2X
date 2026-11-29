#include "pm2/pc98_video_wid.hpp"
#include "pm2/pc98_mini_font.hpp"

#include <algorithm>
#include <limits>
#include <stdexcept>
#include <vector>

namespace pm2 {
namespace {

bool validSurface(const RetailBackgroundState& target) {
    if (target.width <= 0 || target.height <= 0) return false;
    const auto count = static_cast<std::size_t>(target.width) *
                       static_cast<std::size_t>(target.height);
    return target.indexedPixels.size() == count && target.alpha.size() == count;
}

std::size_t putPixel(RetailBackgroundState& target, int x, int y,
                     std::uint8_t color) {
    if (x < 0 || y < 0 || x >= target.width || y >= target.height) return 0U;
    const auto at = static_cast<std::size_t>(y) *
                        static_cast<std::size_t>(target.width) +
                    static_cast<std::size_t>(x);
    const auto value = static_cast<std::uint8_t>(color & 0x0fU);
    const bool changed = target.indexedPixels[at] != value ||
                         target.alpha[at] != 255U;
    target.indexedPixels[at] = value;
    target.alpha[at] = 255U;
    return changed ? 1U : 0U;
}

std::size_t blitPart(RetailBackgroundState& target,
                     const Pc98ItemIconImage* part, int x, int y) {
    if (part == nullptr || part->width <= 0 || part->height <= 0) return 0U;
    const auto count = static_cast<std::size_t>(part->width) *
                       static_cast<std::size_t>(part->height);
    if (part->indexedPixels.size() != count || part->alpha.size() != count)
        return 0U;
    std::size_t changed = 0U;
    for (int py = 0; py < part->height; ++py) {
        for (int px = 0; px < part->width; ++px) {
            const auto source = static_cast<std::size_t>(py) *
                                    static_cast<std::size_t>(part->width) +
                                static_cast<std::size_t>(px);
            if (part->alpha[source] == 0U) continue;
            changed += putPixel(target, x + px, y + py,
                                part->indexedPixels[source]);
        }
    }
    return changed;
}

bool sameRect(const Pc98ByteRect& left, const Pc98ByteRect& right) {
    return left.x.value == right.x.value && left.y == right.y &&
           left.widthBytes == right.widthBytes && left.height == right.height;
}


} // namespace

std::size_t Pc98VideoWid::drawSelectorFrame(
    RetailBackgroundState& target, Pc98TextWindowRect rect,
    const std::array<const Pc98ItemIconImage*, 4>& corners) {
    if (!validSurface(target) || rect.xBytes < 0 || rect.y < 0 ||
        rect.widthBytes < 2 || rect.height < 16) return 0U;

    const std::int64_t left64 = static_cast<std::int64_t>(rect.xBytes) * 8;
    const std::int64_t right64 = left64 +
        static_cast<std::int64_t>(rect.widthBytes) * 8 - 1;
    const std::int64_t top64 = rect.y;
    const std::int64_t bottom64 = top64 + rect.height - 1;
    const int left = static_cast<int>(std::min<std::int64_t>(
        left64, std::numeric_limits<int>::max()));
    const int right = static_cast<int>(std::min<std::int64_t>(
        right64, std::numeric_limits<int>::max()));
    const int top = rect.y;
    const int bottom = static_cast<int>(std::min<std::int64_t>(
        bottom64, std::numeric_limits<int>::max()));
    std::size_t changed = 0U;
    const auto put = [&](int x, int y, std::uint8_t color) {
        changed += putPixel(target, x, y, color);
    };

    // WIDSLCT BASE_SLCT_FLM calls JI_TEXT before WID_GAWA_3T. JI_TEXT uses
    // BOXMCH's 4/0 check pattern over the inclusive selector bounds.
    for (int y = std::max(0, top); y <= std::min(target.height - 1, bottom); ++y) {
        for (int x = std::max(0, left); x <= std::min(target.width - 1, right); ++x) {
            put(x, y, ((x - left + y - top) & 1) == 0 ? 4U : 0U);
        }
    }

    // WID_GAWA_3T reads W3_COL1..4 = 14,3,4,0 and draws all horizontal
    // bevel lines before the vertical lines. W3_COL5 is not used by this
    // routine when FLAG_GAWA_FT is clear, as it is for BASE_SLCT_FLM.
    const auto horizontal = [&](std::int64_t y, std::uint8_t color) {
        if (y < 0 || y >= target.height) return;
        for (int x = std::max(0, left); x <= std::min(target.width - 1, right); ++x)
            put(x, static_cast<int>(y), color);
    };
    horizontal(top64, 0U);
    horizontal(top64 + 1, 14U);
    horizontal(top64 + 2, 3U);
    horizontal(top64 + 3, 4U);
    horizontal(top64 + rect.height - 4, 14U);
    horizontal(top64 + rect.height - 3, 3U);
    horizontal(top64 + rect.height - 2, 4U);
    horizontal(top64 + rect.height - 1, 0U);

    const auto vertical = [&](std::int64_t x, std::int64_t firstY,
                              std::int64_t lastY, std::uint8_t color) {
        if (x < 0 || x >= target.width) return;
        const auto begin = std::max<std::int64_t>(0, firstY);
        const auto end = std::min<std::int64_t>(target.height - 1, lastY);
        for (auto y = begin; y <= end; ++y)
            put(static_cast<int>(x), static_cast<int>(y), color);
    };
    vertical(left64, top64, bottom64, 0U);
    vertical(left64 + 1, top64 + 1, bottom64 - 1, 14U);
    vertical(left64 + 2, top64 + 2, bottom64 - 2, 3U);
    vertical(left64 + 3, top64 + 3, bottom64 - 3, 4U);
    vertical(right64 - 3, top64 + 3, bottom64 - 3, 14U);
    vertical(right64 - 2, top64 + 2, bottom64 - 2, 3U);
    vertical(right64 - 1, top64 + 1, bottom64 - 1, 4U);
    vertical(right64, top64, bottom64, 0U);

    // BASE_SLCT_FLM sets KAZA_PT_NUM=0. WID_KAZARI places FXKAZA records
    // 0..3 clockwise at the four selector corners.
    const std::array<int, 4> cornerX{
        rect.xBytes, rect.xBytes + rect.widthBytes - 2,
        rect.xBytes + rect.widthBytes - 2, rect.xBytes};
    const std::array<int, 4> cornerY{
        rect.y, rect.y, rect.y + rect.height - 16,
        rect.y + rect.height - 16};
    for (std::size_t index = 0; index < corners.size(); ++index) {
        changed += blitPart(target, corners[index], cornerX[index] * 8,
                            cornerY[index]);
    }
    target.active = true;
    target.resource = "WIDSLCT/BASE_SLCT_FLM";
    return changed;
}

std::size_t Pc98VideoWid::updateSelectorSelection(
    Pc98VideoState& video, std::optional<Pc98ByteRect> previous,
    std::optional<Pc98ByteRect> next, bool bothPages,
    std::vector<HardwarePage>* writeTrace) {
    if (previous.has_value() && next.has_value() &&
        sameRect(*previous, *next)) return 0U;

    const auto originalDisplay = video.displayPage();
    const auto currentWrite = video.writePage();
    const auto otherWrite = currentWrite == HardwarePage::Page0
        ? HardwarePage::Page1 : HardwarePage::Page0;
    std::size_t changed = 0U;
    const auto invertOn = [&](HardwarePage page, const Pc98ByteRect& rect) {
        if (writeTrace != nullptr) writeTrace->push_back(page);
        video.selectPages(originalDisplay, page);
        changed += invertSelectorRow(video.legacyWritePage(), rect);
    };
    const auto invertTransition = [&](const std::optional<Pc98ByteRect>& rect) {
        if (!rect.has_value()) return;
        if (bothPages) invertOn(otherWrite, *rect);
        invertOn(currentWrite, *rect);
    };

    // WIDSLCT XBOXOFF restores the previous selected word before XBOXON
    // paints the next one. In two-page mode each source box operation writes
    // the opposite VRAM bank first, then the current bank.
    invertTransition(previous);
    invertTransition(next);
    video.selectPages(originalDisplay, currentWrite);
    return changed;
}

std::size_t Pc98VideoWid::drawGawaFrame(
    RetailBackgroundState& target, Pc98TextWindowRect rect, bool fifthBand,
    const Pc98VideoFrameAssets& assets, bool drawMultiCorners,
    std::array<std::uint8_t, 4> bands) {
    if (!validSurface(target) || rect.widthBytes <= 0 || rect.height <= 0)
        return 0U;
    const int left = rect.xBytes * 8;
    const int right = left + rect.widthBytes * 8 - 1;
    const int top = rect.y;
    const int bottom = top + rect.height - 1;
    std::size_t changed = 0U;
    const auto put = [&](int x, int y, int color) {
        changed += putPixel(target, x, y, static_cast<std::uint8_t>(color));
    };
    for (int y = top; y <= bottom; ++y) {
        for (int x = left; x <= right; ++x)
            put(x, y, ((x - left + y - top) & 1) == 0 ? 4 : 0);
    }
    const auto horizontal = [&](int y, int color) {
        for (int x = left; x <= right; ++x) put(x, y, color);
    };
    horizontal(top, bands[0]);
    horizontal(top + 1, bands[1]);
    horizontal(top + 2, bands[2]);
    horizontal(top + 3, bands[3]);
    if (fifthBand) horizontal(top + 4, 4);
    if (fifthBand) {
        horizontal(top + rect.height - 5, 4);
        horizontal(top + rect.height - 4, bands[1]);
        horizontal(top + rect.height - 3, bands[2]);
        horizontal(top + rect.height - 2, bands[3]);
        horizontal(bottom, bands[0]);
    } else {
        horizontal(top + rect.height - 4, bands[1]);
        horizontal(top + rect.height - 3, bands[2]);
        horizontal(top + rect.height - 2, bands[3]);
        horizontal(bottom, bands[0]);
    }
    const auto vertical = [&](int x, int firstY, int lastY, int color) {
        for (int y = firstY; y <= lastY; ++y) put(x, y, color);
    };
    vertical(left, top, bottom, bands[0]);
    vertical(left + 1, top + 1, bottom - 1, bands[1]);
    vertical(left + 2, top + 2, bottom - 2, bands[2]);
    vertical(left + 3, top + 3, bottom - 3, bands[3]);
    if (fifthBand) {
        vertical(left + 4, top + 4, bottom - 4, 4);
        vertical(right - 4, top + 4, bottom - 4, 4);
    }
    vertical(right - 3, top + 3, bottom - 3, bands[1]);
    vertical(right - 2, top + 2, bottom - 2, bands[2]);
    vertical(right - 1, top + 1, bottom - 1, bands[3]);
    vertical(right, top, bottom, bands[0]);

    const std::array<int, 4> cornerX{
        rect.xBytes, rect.xBytes + rect.widthBytes - 2,
        rect.xBytes + rect.widthBytes - 2, rect.xBytes};
    const std::array<int, 4> cornerY{
        top, top, top + rect.height - 5, top + rect.height - 5};
    for (std::size_t index = 0; index < cornerX.size(); ++index) {
        changed += blitPart(target, assets.thinCorners[index],
                            cornerX[index] * 8, cornerY[index]);
    }
    // BASE_MLUT_FLAME places the large decorations only after
    // WID_GAWA_1T has completed all four thin corners.
    if (drawMultiCorners) {
        for (std::size_t index = 0; index < cornerX.size(); ++index) {
            const int y = index < 2U ? top : top + rect.height - 16;
            changed += blitPart(target, assets.multiCorners[index],
                                cornerX[index] * 8, y);
        }
    }
    target.active = true;
    target.resource = "WIDTEXT/WID_GAWA";
    return changed;
}

std::size_t Pc98VideoWid::drawWIDMULTFocusFrame(
    RetailBackgroundState& target, Pc98TextWindowRect rect, bool focused,
    const Pc98VideoFrameAssets& assets) {
    if (!validSurface(target) || rect.widthBytes < 2 || rect.height < 8)
        return 0U;
    const int left = rect.xBytes * 8, right = left + rect.widthBytes * 8 - 1;
    const int top = rect.y, bottom = top + rect.height - 1;
    // WIDFREAM W_COL1..4 = 15,8,7,0; W2_COL1..4 = 15.
    // BASE_MLUT_FLAME clears FLAG_GAWA_FT before entering WIDMAIN.
    const std::array<std::uint8_t,4> colors = focused
        ? std::array<std::uint8_t,4>{15,15,15,15}
        : std::array<std::uint8_t,4>{0,15,8,7};
    std::size_t changed = 0;
    for (int k = 0; k < 4; ++k) {
        for (int x = left; x <= right; ++x) {
            changed += putPixel(target,x,top+k,colors[k]);
            changed += putPixel(target,x,bottom-3+k,colors[(k+1)%4]);
        }
    }
    for (int k = 0; k < 4; ++k) {
        for (int y = top+k; y <= bottom-k; ++y) {
            changed += putPixel(target,left+k,y,colors[k]);
            changed += putPixel(target,right-k,y,colors[k==0?0:4-k]);
        }
    }
    // OFF uses KAZA_PT_NUM=8, WID_KAZA2N; ON has no corner pass.
    if (!focused) {
        for (std::size_t i=0;i<4;++i) {
            const int x = (i==1 || i==2) ? right-15 : left;
            const int y = i<2 ? top : bottom-4;
            changed += blitPart(target,assets.thinCorners[i],x,y);
        }
    }
    target.active = true;
    return changed;
}

std::size_t Pc98VideoWid::drawDiskErrorWindow(
    RetailBackgroundState& target, std::string_view filename,
    const Pc98GlyphAtlas* atlas, std::string& diagnostic) {
    if (!validSurface(target) || target.width != 640 || target.height != 400) {
        diagnostic = "WIDDISK error window requires the PC-98 640x400 source page";
        return 0U;
    }

    // WIDDISK.ASM defaults: x=17 bytes, y=175 scanlines, size=(46,58).
    // BOX_CALC and WID_GAWA draw the inclusive frame through x=503,y=232.
    constexpr int xByte = 17;
    constexpr int yTop = 175;
    constexpr int widthBytes = 46;
    constexpr int height = 58;
    constexpr int left = xByte * 8;
    constexpr int right = (xByte + widthBytes) * 8 - 1;
    std::size_t changed = 0U;
    const auto put = [&](int x, int y, std::uint8_t color) {
        changed += putPixel(target, x, y, color);
    };
    const auto checkFill = [&](int x, int y, int width, int heightPixels) {
        for (int row = 0; row < heightPixels; ++row) {
            for (int column = 0; column < width; ++column) {
                put(x + column, y + row,
                    ((column + row) & 1) == 0 ? 4U : 0U);
            }
        }
    };

    // JI_TEXT/BOXMCH interior, followed by WID_GAWA's exact five-color bevel.
    checkFill(left, yTop, widthBytes * 8, height);
    const auto horizontal = [&](int y, std::uint8_t color) {
        for (int x = left; x <= right; ++x) put(x, y, color);
    };
    horizontal(yTop, 0U);
    horizontal(yTop + 1, 15U);
    horizontal(yTop + 2, 8U);
    horizontal(yTop + 3, 7U);
    horizontal(yTop + height - 4, 15U);
    horizontal(yTop + height - 3, 8U);
    horizontal(yTop + height - 2, 7U);
    horizontal(yTop + height - 1, 0U);
    const auto vertical = [&](int x, int firstY, int lastY, std::uint8_t color) {
        for (int y = firstY; y <= lastY; ++y) put(x, y, color);
    };
    const int lastVertical = yTop + height - 1;
    vertical(left, yTop, lastVertical, 0U);
    vertical(left + 1, yTop + 1, lastVertical - 1, 15U);
    vertical(left + 2, yTop + 2, lastVertical - 2, 8U);
    vertical(left + 3, yTop + 3, lastVertical - 3, 7U);
    vertical(right - 3, yTop + 3, lastVertical - 3, 15U);
    vertical(right - 2, yTop + 2, lastVertical - 2, 8U);
    vertical(right - 1, yTop + 1, lastVertical - 1, 7U);
    vertical(right, yTop, lastVertical, 0U);

    // WID1PRINT clears 41 graph bytes (CLRLEN=40, then INC AX) with the
    // source checker before VTXPOR draws its 16x16 text in palette 15.
    const auto line = [&](std::string_view text, int y) {
        checkFill(19 * 8, y, 41 * 8, 16);
        const auto raster = rasterizeDirectVtxText(
            target, atlas, text, 19, y, 0, 15U, 1);
        if (!raster.success && diagnostic.empty()) diagnostic = raster.diagnostic;
    };
    line("SYSTEM ERROR", yTop + 6);
    line("\203\164\203\100\203\103\203\213\202\252\214\251\202\302\202\251\202\350\202\334\202\271\202\361",
         yTop + 26);

    // WIDDISK_PATH uses MITPRN: an 8x8, color-15 OR write for each source
    // byte, advancing one graph byte per character.
    int pathX = 19 * 8;
    for (const unsigned char character : filename) {
        const auto rows = pc98MitAsciiRows8x8(character);
        if (!rows.empty()) {
            for (int row = 0; row < 8; ++row) {
                for (int column = 0; column < 8; ++column) {
                    if ((rows[static_cast<std::size_t>(row)] &
                         (0x80U >> column)) != 0U) {
                        put(pathX + column, yTop + 46 + row, 15U);
                    }
                }
            }
        }
        pathX += 8;
    }
    target.active = true;
    target.resource = "KOSO3/DSKWID_ERR_MSG->KOSO4/WIDDISK";
    return changed;
}

std::size_t Pc98VideoWid::drawSpecialTextFrame(
    RetailBackgroundState& target, int xBytes, int y,
    const Pc98VideoFrameAssets& assets, std::string& diagnostic) {
    if (!validSurface(target) || assets.specialFrame == nullptr) {
        diagnostic = "PC-98 special text frame SSTEXT2.PT1 unavailable";
        return 0U;
    }
    target.active = true;
    target.resource = "SSTEXT2.PT1";
    // WID_FLAME_SYU_TEXT uses MASK_PTX (destination AND mask, OR image).
    const auto& part = *assets.specialFrame;
    const auto count = static_cast<std::size_t>(part.width) * part.height;
    if (part.width <= 0 || part.height <= 0 || part.indexedPixels.size() != count ||
        part.alpha.size() != count) return 0U;
    std::size_t changed = 0;
    for (int py = 0; py < part.height; ++py) for (int px = 0; px < part.width; ++px) {
        const int dx = xBytes * 8 + px, dy = y + py;
        if (dx < 0 || dx >= target.width || dy < 0 || dy >= target.height) continue;
        const auto i = static_cast<std::size_t>(py) * part.width + px;
        const auto pixel = part.indexedPixels[i];
        if (part.alpha[i] == 0U && pixel == 0U) continue;
        const auto dst = static_cast<std::size_t>(dy) * target.width + dx;
        changed += putPixel(target, dx, dy, part.alpha[i] ? pixel : target.indexedPixels[dst] | pixel);
    }
    return changed;
}

std::size_t Pc98VideoWid::drawFace(RetailBackgroundState& target,
                                       const RetailFaceState& face) {
    if (!face.active || !validSurface(target) || face.width <= 0 ||
        face.height <= 0) return 0U;
    const auto count = static_cast<std::size_t>(face.width) *
                       static_cast<std::size_t>(face.height);
    if (face.indexedPixels.size() != count || face.alpha.size() != count)
        return 0U;
    const int left = face.destinationXBytes * 8;
    std::size_t changed = 0U;
    for (int y = 0; y < face.height; ++y) {
        for (int x = 0; x < face.width; ++x) {
            const auto source = static_cast<std::size_t>(y) *
                                    static_cast<std::size_t>(face.width) +
                                static_cast<std::size_t>(x);
            if (face.alpha[source] == 0U) continue;
            changed += putPixel(target, left + x, face.destinationY + y,
                                face.indexedPixels[source]);
        }
    }
    target.active = true;
    target.resource = face.resource;
    return changed;
}

std::size_t Pc98VideoWid::clearText(RetailBackgroundState& target,
                                        Pc98ByteRect rect,
                                        int backgroundStyle) {
    if (!validSurface(target) || rect.widthBytes == 0U || rect.height == 0U ||
        (backgroundStyle < 0 || backgroundStyle > 2)) return 0U;
    const int left = static_cast<int>(rect.x.value) * 8;
    const int right = left + static_cast<int>(rect.widthBytes) * 8;
    const int top = static_cast<int>(rect.y);
    const int bottom = top + static_cast<int>(rect.height);
    std::size_t changed = 0U;
    for (int y = std::max(0, top); y < std::min(target.height, bottom); ++y) {
        for (int x = std::max(0, left); x < std::min(target.width, right); ++x) {
            const auto color = backgroundStyle == 0
                ? static_cast<std::uint8_t>(((x - left + y - top) & 1) == 0 ? 4 : 0)
                : static_cast<std::uint8_t>(backgroundStyle == 1 ? 0 : 1);
            changed += putPixel(target, x, y, color);
        }
    }
    return changed;
}

std::size_t Pc98VideoWid::invertSelectorRow(
    RetailBackgroundState& target, Pc98ByteRect rect,
    std::uint8_t planeMask) {
    if (!validSurface(target) || rect.widthBytes == 0U || rect.height == 0U ||
        planeMask == 0U || planeMask > 0x0fU) return 0U;
    const auto left = static_cast<std::int64_t>(rect.x.value) * 8;
    const auto top = static_cast<std::int64_t>(rect.y);
    const auto right = left + static_cast<std::int64_t>(rect.widthBytes) * 8;
    const auto bottom = top + static_cast<std::int64_t>(rect.height);
    const auto clippedLeft = std::max<std::int64_t>(0, left);
    const auto clippedTop = std::max<std::int64_t>(0, top);
    const auto clippedRight = std::min<std::int64_t>(target.width, right);
    const auto clippedBottom = std::min<std::int64_t>(target.height, bottom);
    if (clippedRight <= clippedLeft || clippedBottom <= clippedTop) return 0U;

    std::size_t changed = 0U;
    for (auto y = clippedTop; y < clippedBottom; ++y) {
        for (auto x = clippedLeft; x < clippedRight; ++x) {
            const auto at = static_cast<std::size_t>(y) *
                                static_cast<std::size_t>(target.width) +
                            static_cast<std::size_t>(x);
            const auto value = static_cast<std::uint8_t>(
                (target.indexedPixels[at] ^ planeMask) & 0x0fU);
            if (target.indexedPixels[at] != value) {
                target.indexedPixels[at] = value;
                ++changed;
            }
        }
    }
    return changed;
}

Pc98VtxRasterResult Pc98VideoWid::rasterizeDirectVtxText(
    RetailBackgroundState& target, const Pc98GlyphAtlas* atlas,
    std::string_view text, int xBytes, int y, int sizeMode,
    std::uint8_t colorIndex, int mode) {
    Pc98VtxRasterResult result;
    result.cursorXBytes = xBytes;
    result.cursorY = y;
    if (!validSurface(target) || !atlas) {
        result.diagnostic = "direct VTX surface/font/style unavailable";
        return result;
    }
    if (mode < 0 || mode > 2) mode = 0;
    const auto writeMode = mode == 0 ? Pc98VtxWriteMode::Pset
        : mode == 1 ? Pc98VtxWriteMode::Or : Pc98VtxWriteMode::Fuchi;
    const auto widthBytes = target.width > 0
        ? static_cast<std::uint32_t>((target.width + 7) / 8) : 0U;
    Pc98VtxLayout layout{
        Pc98ByteRect{Pc98ByteX{0U}, 0U, widthBytes,
                     target.height > 0 ? static_cast<std::uint32_t>(target.height) : 0U},
        xBytes, y, sizeMode == 0 ? 16 : sizeMode == 2 ? 24 : 32,
        1, false, xBytes, false};
    Pc98VtxWriteStyle style{sizeMode, colorIndex, writeMode,
                            writeMode != Pc98VtxWriteMode::Fuchi && sizeMode == 0};
    result = Pc98VtxWriter::rasterizeVisible(
        target, *atlas, text, style, layout);
    if (!result.success) return result;
    target.active = true;
    target.resource = "PICTUER/PT_USER_VTXPRN";
    return result;
}

Pc98VtxRasterResult Pc98VideoWid::rasterizeVtxText(
    RetailBackgroundState& target, const Pc98GlyphAtlas* atlas,
    std::string_view shiftJis, Pc98ByteRect clip, int cursorXBytes,
    int cursorY, int sizeMode, std::uint8_t colorIndex,
    int lineStepScanlines, int backgroundStyle, bool outlined,
    bool thickenSmall, bool wrapAndScroll) {
    return rasterizeVtxText(target, atlas, shiftJis, clip, cursorXBytes, cursorY,
        sizeMode, colorIndex, lineStepScanlines, backgroundStyle, outlined,
        thickenSmall, wrapAndScroll, cursorXBytes, true);
}

Pc98VtxRasterResult Pc98VideoWid::rasterizeVtxText(
    RetailBackgroundState& target, const Pc98GlyphAtlas* atlas,
    std::string_view shiftJis, Pc98ByteRect clip, int cursorXBytes,
    int cursorY, int sizeMode, std::uint8_t colorIndex,
    int lineStepScanlines, int backgroundStyle, bool outlined,
    bool thickenSmall, bool wrapAndScroll, int lineOriginXBytes, bool advanceLine,
    int maxByteColumns, int maxLines) {
    Pc98VtxRasterResult result;
    result.cursorXBytes = cursorXBytes;
    result.cursorY = cursorY;
    if (atlas == nullptr || atlas->glyphs.empty()) {
        result.diagnostic = "PC-98 glyph atlas is unavailable for VTX raster";
        return result;
    }
    const Pc98VtxLayout layout{clip, cursorXBytes, cursorY,
        lineStepScanlines, backgroundStyle, wrapAndScroll,
        lineOriginXBytes, advanceLine, wrapAndScroll, maxByteColumns, maxLines};
    const Pc98VtxWriteStyle style{sizeMode, colorIndex,
        outlined ? Pc98VtxWriteMode::Fuchi : Pc98VtxWriteMode::Or,
        thickenSmall};
    result = Pc98VtxWriter::rasterizeVisible(
        target, *atlas, shiftJis, style, layout);
    if (!result.success) return result;
    target.active = true;
    target.resource = "WIDTEXT/VTXPRA";
    return result;
}

std::size_t Pc98VideoWid::restoreCapturedRecords(
    RetailBackgroundState& target, std::span<const CapturedVram> records) {
    if (!validSurface(target))
        throw std::invalid_argument("PC-98 backup restore target is invalid");
    std::size_t changed = 0U;
    for (const auto& locator : records) {
        const auto part = locator.readCurrent();
        if ((part.attribute != Pt1Attribute::Uncompressed &&
             part.attribute != Pt1Attribute::Compressed) ||
            part.widthBytes == 0U || part.height == 0U) {
            throw std::invalid_argument("PC-98 backup record is not a drawable PT1 image");
        }
        const Pc98PutRequest request{
            Pc98PixelRect{Pc98PixelX{0U}, 0U,
                          static_cast<std::uint32_t>(part.widthBytes) * 8U,
                          part.height},
            Pc98VideoPoint{static_cast<std::int32_t>(part.x) * 8,
                           static_cast<std::int32_t>(part.y)},
            Pc98PutOperation::Replace, 0x0fU};
        changed += Pc98VideoCommands::put(target, part, nullptr, request);
    }
    return changed;
}

} // namespace pm2
