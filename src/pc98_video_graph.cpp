#include "pm2/pc98_video_graph.hpp"

#include "pm2/pc98_layout.hpp"
#include "pm2/pc98_resource_catalog.hpp"
#include "pm2/pc98_video_wid.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <string>

namespace pm2 {
namespace {

bool validTarget(const RetailBackgroundState& target) {
    return target.width > 0 && target.height > 0 &&
        target.indexedPixels.size() == static_cast<std::size_t>(target.width) *
                                           static_cast<std::size_t>(target.height) &&
        target.alpha.size() == target.indexedPixels.size();
}

bool putPixel(RetailBackgroundState& target, int x, int y, int color) {
    if (x < 0 || y < 0 || x >= target.width || y >= target.height) return false;
    const auto offset = static_cast<std::size_t>(y) *
                            static_cast<std::size_t>(target.width) +
                        static_cast<std::size_t>(x);
    target.indexedPixels[offset] = static_cast<std::uint8_t>(color & 0x0f);
    target.alpha[offset] = 255U;
    return true;
}

struct Pc98BarStripe {
    int scanlines;
    std::uint8_t color;
    int alternateColor{-1};
};

// KOSO2/EFECT3.ASM DRAW_BAR. A regular stripe calls DLINEH; a paired stripe
// calls DLINEHBT with 0xAA then 0x55, producing a VRAM-X anchored checker.
constexpr std::array<Pc98BarStripe, 9> kPc98GraphBarFilled{{
    {1, 10}, {1, 5}, {1, 10}, {1, 3}, {1, 15}, {1, 3},
    {3, 10}, {1, 5}, {1, 10},
}};
constexpr std::array<Pc98BarStripe, 5> kPc98GraphBarTail1{{
    {1, 10}, {1, 5}, {7, 10}, {1, 5}, {1, 10},
}};
constexpr std::array<Pc98BarStripe, 5> kPc98GraphBarTail2{{
    {1, 10}, {1, 5}, {7, 5}, {1, 5}, {1, 10},
}};
constexpr std::array<Pc98BarStripe, 5> kPc98GraphBarTail3{{
    {1, 4}, {1, 5}, {7, 6, 5}, {1, 5}, {1, 4},
}};
constexpr std::array<Pc98BarStripe, 5> kPc98GraphBarTail4{{
    {1, 5}, {1, 5}, {7, 6}, {1, 5}, {1, 5},
}};
constexpr std::array<Pc98BarStripe, 5> kPc98GraphBarTail5{{
    {1, 6}, {1, 5}, {7, 6, 0}, {1, 5}, {1, 6},
}};
constexpr std::array<Pc98BarStripe, 5> kPc98GraphBarTail6{{
    {1, 0}, {1, 5}, {7, 6, 0}, {1, 5}, {1, 6},
}};
constexpr std::array<Pc98BarStripe, 5> kPc98GraphBarTail8{{
    {1, 0}, {1, 5, 6}, {7, 6, 0}, {1, 5, 6}, {1, 6},
}};
constexpr std::array<Pc98BarStripe, 5> kPc98GraphBarTail9{{
    {1, 0}, {1, 6}, {7, 6, 0}, {1, 6}, {1, 6},
}};
constexpr std::array<Pc98BarStripe, 5> kPc98GraphBarTailEnd{{
    {1, 0}, {1, 0}, {7, 6, 0}, {1, 6}, {1, 6},
}};
constexpr std::array<Pc98BarStripe, 1> kPc98GraphBarCap{{{11, 4}}};

std::size_t drawPc98BarLine(RetailBackgroundState& target, int x1, int x2,
                            int y, int height, std::uint8_t color) {
    const int left = std::max(0, std::min(x1, x2));
    const int right = std::min(target.width - 1, std::max(x1, x2));
    if (height <= 0 || left > right) return 0U;
    std::size_t changed = 0U;
    for (int dy = 0; dy < height; ++dy) {
        const int py = y + dy;
        if (py < 0 || py >= target.height) continue;
        for (int px = left; px <= right; ++px)
            changed += putPixel(target, px, py, color) ? 1U : 0U;
    }
    return changed;
}

std::size_t drawPc98BarPatternLine(RetailBackgroundState& target,
                                   int x1, int x2, int y, int height,
                                   std::uint8_t firstColor,
                                   std::uint8_t secondColor) {
    const int left = std::max(0, std::min(x1, x2));
    const int right = std::min(target.width - 1, std::max(x1, x2));
    if (height <= 0 || left > right) return 0U;
    std::size_t changed = 0U;
    for (int dy = 0; dy < height; ++dy) {
        const int py = y + dy;
        if (py < 0 || py >= target.height) continue;
        for (int px = left; px <= right; ++px) {
            // V98DLINEHBT starts each call with its AL bit pattern, aligned
            // to the PC-98 byte column, then RORs once per scanline.
            const bool first = (px % 2) == (dy % 2);
            changed += putPixel(target, px, py,
                                first ? firstColor : secondColor) ? 1U : 0U;
        }
    }
    return changed;
}

template <std::size_t StripeCount>
bool drawPc98BarSection(RetailBackgroundState& target, int startX, int startY,
                        int endX, int sectionWidth,
                        const std::array<Pc98BarStripe, StripeCount>& stripes,
                        std::size_t& changed) {
    // A full-width bar can leave the next section one pixel past the edge.
    // A reversed line would be normalized by the line writer and hit the frame.
    if (startX > endX) return true;
    const int requestedEnd = startX + sectionWidth - 1;
    const bool clipped = requestedEnd > endX;
    const int lineEnd = clipped ? endX : requestedEnd;
    int lineY = startY;
    for (const auto& stripe : stripes) {
        if (stripe.alternateColor < 0) {
            changed += drawPc98BarLine(target, startX, lineEnd, lineY,
                stripe.scanlines, stripe.color);
        } else {
            changed += drawPc98BarPatternLine(target, startX, lineEnd, lineY,
                stripe.scanlines, stripe.color,
                static_cast<std::uint8_t>(stripe.alternateColor));
        }
        lineY += stripe.scanlines;
    }
    return clipped;
}

int tournamentPixelX(int graphByteX) {
    return graphByteX * kPc98GraphBytePixelWidth;
}

int tournamentPixelY(int graphY) {
    return graphY * kPc98GraphBytePixelWidth;
}

void drawTournamentSegment(RetailBackgroundState& target,
                           Pc98TournamentGraphPoint first,
                           Pc98TournamentGraphPoint second,
                           int color, bool decorative) {
    const int fromX = tournamentPixelX(first.x);
    const int fromY = tournamentPixelY(first.y);
    const int toX = tournamentPixelX(second.x);
    const int toY = tournamentPixelY(second.y);
    const int thickness = decorative
        ? Pc98TournamentLayout::decorativeLineWidthScanlines
        : Pc98TournamentLayout::lineWidthScanlines;
    if (fromY == toY) {
        const int left = std::min(fromX, toX) -
                         Pc98TournamentLayout::lineStartInset;
        const int top = fromY - (decorative
            ? Pc98TournamentLayout::decorativeVerticalStartInset
            : Pc98TournamentLayout::lineStartInset);
        for (int y = top; y < top + thickness; ++y)
            for (int x = left; x <= std::max(fromX, toX); ++x)
                putPixel(target, x, y, color);
    } else if (fromX == toX) {
        const int top = std::min(fromY, toY) -
            (decorative ? Pc98TournamentLayout::decorativeVerticalStartInset
                        : Pc98TournamentLayout::lineStartInset);
        const int bottom = std::max(fromY, toY) +
            (decorative ? Pc98TournamentLayout::decorativeVerticalEndExtension
                        : Pc98TournamentLayout::lineStartInset);
        const int left = fromX - (decorative
            ? Pc98TournamentLayout::decorativeHorizontalInset
            : Pc98TournamentLayout::lineStartInset);
        for (int x = left; x < left + thickness; ++x)
            for (int y = top; y <= bottom; ++y)
                putPixel(target, x, y, color);
    }
}

void drawTournamentEntryFrame(RetailBackgroundState& target,
                              const Pc98VisualCatalog* visuals,
                              Pc98GraphByteScanlineAnchor origin) {
    // WID_FLAME_TOUR_NAME delegates to BASE_FLAME / WID_GAWA_1T.
    Pc98VideoFrameAssets assets;
    if (visuals != nullptr) {
        for (std::size_t i = 0; i < assets.thinCorners.size(); ++i)
            assets.thinCorners[i] = visuals->thinFrameCorner(i);
    }
    (void)Pc98VideoWid::drawGawaFrame(target,
        {origin.xBytes, origin.yScanline,
         Pc98TournamentLayout::entryBoxWidthBytes,
         Pc98TournamentLayout::entryBoxHeightScanlines},
        false, assets, false);
}

void drawTournamentEntryName(RetailBackgroundState& target,
                             const RetailTournamentState& tournament,
                             int entryNumber, const Pc98GlyphAtlas* atlas,
                             const Pc98VisualCatalog* visuals,
                             std::string& diagnostic) {
    const auto origin = Pc98TournamentLayout::entryBoxOrigin(entryNumber);
    drawTournamentEntryFrame(target, visuals, origin);
    const auto nameIndex = static_cast<std::size_t>(entryNumber - 1);
    const auto textX = origin.xBytes +
                       Pc98TournamentLayout::entryNameOffset.xBytes;
    const auto textY = origin.yScanline +
                       Pc98TournamentLayout::entryNameOffset.yScanline;
    const auto color = tournament.entryResults[nameIndex] == 2
        ? Pc98TournamentLayout::entryNameLoserColorIndex
        : Pc98TournamentLayout::entryNameWinnerColorIndex;
    if (tournament.entryNames[nameIndex].empty()) return;

    const auto result = Pc98VideoWid::rasterizeDirectVtxText(
        target, atlas, tournament.entryNames[nameIndex],
        textX, textY, Pc98TournamentLayout::entryNameSizeMode,
        static_cast<std::uint8_t>(color), 1); // NAME_PRINT uses VTXPOR.
    if (!result.success && !result.diagnostic.empty() &&
        diagnostic.find(result.diagnostic) == std::string::npos) {
        if (!diagnostic.empty()) diagnostic += "; ";
        diagnostic += result.diagnostic;
    }
}

} // namespace

std::size_t Pc98VideoGraph::rasterizeGenericFrame(
    RetailBackgroundState& target, int xBytes, int y, int count,
    const Pc98VisualCatalog* visuals,
    std::string_view sourceScript, std::size_t sourceLine) {
    if (!validTarget(target) || count < 0 || count > 64 || xBytes < 0 || y < 0) return 0U;
    constexpr int kWidthBytes = Pc98ProfileStatusLayout::proportionFrameWidthBytes;
    constexpr int kRowHeight = Pc98ProfileStatusLayout::graphRowHeightScanlines;
    const int height = Pc98ProfileStatusLayout::proportionTopBottomScanlines +
                       count * kRowHeight;
    if (xBytes + kWidthBytes > target.width / 8 || y + height > target.height)
        return 0U;
    Pc98VideoFrameAssets assets;
    if (visuals != nullptr) {
        for (std::size_t i = 0; i < assets.thinCorners.size(); ++i)
            assets.thinCorners[i] = visuals->thinFrameCorner(i);
    }
    const auto changed = Pc98VideoWid::drawGawaFrame(target,
        Pc98TextWindowRect{xBytes, y, kWidthBytes, height}, false, assets, false);
    target.active = true;
    target.resource = "WIDGRAP/WID_PR_FRAME";
    target.sourceScript = sourceScript;
    target.sourceLine = sourceLine;
    return changed;
}

std::size_t Pc98VideoGraph::rasterizeGenericRowBackground(
    RetailBackgroundState& target, int windowType, int xBytes, int y, int row) {
    if (!validTarget(target) || windowType < 1 || windowType > 5 ||
        xBytes < 0 || xBytes >= target.width / 8 || y < 0 ||
        y >= target.height || row < 0 || row >= 64) return 0U;
    // WIDFREAM.ASM WID_FLAME_GRPONE type-specific label background,
    // value/graph cells, eight-pixel tick cadence and row divider.
    constexpr std::array<std::uint8_t, 5> labelA{5, 4, 3, 9, 6};
    constexpr std::array<std::uint8_t, 5> labelB{6, 5, 5, 7, 10};
    const int type = windowType - 1;
    const int rowX = (xBytes + Pc98ProfileStatusLayout::graphLeftInsetBytes) * 8;
    constexpr int labelWidth = 8 * 8, valueWidth = 3 * 8, graphWidth = 11 * 8;
    const auto put = [&](int px, int py, std::uint8_t index) {
        const auto offset = std::size_t(py) * std::size_t(target.width) + std::size_t(px);
        target.indexedPixels[offset] = index;
        target.alpha[offset] = 255U;
    };
    const int top = y + Pc98ProfileStatusLayout::graphTopInsetScanlines +
                    row * Pc98ProfileStatusLayout::graphRowHeightScanlines;
    if (rowX + labelWidth + valueWidth + graphWidth > target.width ||
        top > target.height - 16) return 0U;
    for (int dy = 0; dy < 16; ++dy) {
        for (int dx = 0; dx < labelWidth; ++dx)
            put(rowX + dx, top + dy, ((dx + dy) & 1) == 0 ? labelA[type] : labelB[type]);
        for (int dx = 0; dx < valueWidth; ++dx)
            put(rowX + labelWidth + dx, top + dy, 0);
        for (int dx = 0; dx < graphWidth; ++dx)
            put(rowX + labelWidth + valueWidth + dx, top + dy, 5);
    }
    const int graphX = rowX + labelWidth + valueWidth;
    for (int tick = 0; tick < 10; ++tick)
        for (int dy = 11; dy <= 14; ++dy)
            put(graphX + 7 + tick * 8, top + dy, 1);
    for (int dx = 0; dx < labelWidth + valueWidth + graphWidth; ++dx)
        put(rowX + dx, top + 15, 6);
    target.active = true;
    return 16U * (labelWidth + valueWidth + graphWidth);
}

std::size_t Pc98VideoGraph::rasterizeRecordBar(
    RetailBackgroundState& target, int kind, int xBytes, int y, int row,
    int value, std::string_view sourceScript, std::size_t sourceLine) {
    if (!validTarget(target) || row < 0 || row >= 64 || xBytes < 0 ||
        xBytes >= target.width / 8 || y < 0 || y >= target.height) return 0U;

    int barOffsetBytes = 0;
    int barWidthBytes = 0;
    int scale = 0;
    if (kind == 1) {
        barOffsetBytes = Pc98ProfileStatusLayout::graphLeftInsetBytes +
                         Pc98ProfileStatusLayout::genericBarOffsetBytes;
        barWidthBytes = Pc98ProfileStatusLayout::genericBarWidthBytes;
        scale = Pc98ProfileStatusLayout::genericGraphScale;
    } else if (kind == 7) {
        barOffsetBytes = Pc98ProfileStatusLayout::graphLeftInsetBytes +
                         Pc98ProfileStatusLayout::proportionBarOffsetBytes;
        barWidthBytes = Pc98ProfileStatusLayout::proportionBarWidthBytes;
        scale = Pc98ProfileStatusLayout::proportionGraphScale;
    } else {
        return 0U;
    }

    std::size_t changed = 0U;
    const int startX =
        (xBytes + barOffsetBytes) * kPc98GraphBytePixelWidth;
    const int startY = y + Pc98ProfileStatusLayout::graphTopInsetScanlines +
        row * Pc98ProfileStatusLayout::graphRowHeightScanlines +
        Pc98ProfileStatusLayout::graphBarOffsetScanlines;
    const int endX = startX + barWidthBytes * kPc98GraphBytePixelWidth - 1;
    const auto length = value <= 0 ? 0 : static_cast<int>(std::min<std::int64_t>(
        barWidthBytes * kPc98GraphBytePixelWidth,
        (static_cast<std::int64_t>(value) + scale - 1) / scale));

    // GRP_DRAW computes ceil(value / scale), clamps to the graph width, then
    // calls EF_BAR_LINE. Port DRAW_BAR's source sections and its clipped
    // DLINEH/DLINEHBT endpoint behavior instead of painting an index-8 block.
    int nextX = startX;
    bool continueDrawing = true;
    if (length > 0) {
        continueDrawing = !drawPc98BarSection(
            target, nextX, startY, endX, length, kPc98GraphBarFilled, changed);
        if (continueDrawing) nextX += length;
    }

    const auto drawSection = [&](int width, const auto& stripes) {
        const bool clipped = drawPc98BarSection(
            target, nextX, startY, endX, width, stripes, changed);
        if (!clipped) nextX += width;
        return !clipped;
    };
    if (continueDrawing) continueDrawing = drawSection(1, kPc98GraphBarTail1);
    if (continueDrawing) continueDrawing = drawSection(2, kPc98GraphBarTail2);
    if (continueDrawing) continueDrawing = drawSection(2, kPc98GraphBarTail3);
    if (continueDrawing) continueDrawing = drawSection(2, kPc98GraphBarTail4);
    if (continueDrawing) continueDrawing = drawSection(3, kPc98GraphBarTail5);
    if (continueDrawing) continueDrawing = drawSection(4, kPc98GraphBarTail6);
    if (continueDrawing) continueDrawing = drawSection(3, kPc98GraphBarTail6);
    if (continueDrawing) continueDrawing = drawSection(4, kPc98GraphBarTail8);
    if (continueDrawing) continueDrawing = drawSection(12, kPc98GraphBarTail9);

    bool drawCap = false;
    if (continueDrawing) {
        const int tailLength = endX - nextX;
        if (tailLength < 0) {
            continueDrawing = false;
        } else if (tailLength == 0) {
            drawCap = true;
        } else {
            continueDrawing = drawSection(tailLength, kPc98GraphBarTailEnd);
            // DRAW_BAR exits after its variable-width tail when LENBAR is 0.
            if (length == 0) continueDrawing = false;
            else drawCap = continueDrawing;
        }
    }
    if (drawCap)
        (void)drawPc98BarSection(target, endX, startY, endX, 1,
                                 kPc98GraphBarCap, changed);

    if (changed != 0U) {
        target.active = true;
        target.resource = "WIDGRAP/EFECT3.DRAW_BAR";
        target.sourceScript = sourceScript;
        target.sourceLine = sourceLine;
    }
    return changed;
}

std::size_t Pc98VideoGraph::rasterizeGenericRecordLamp(
    RetailBackgroundState& target, int xBytes, int y, int row, int color,
    std::string_view sourceScript, std::size_t sourceLine) {
    if (!validTarget(target) || xBytes < 0 || xBytes >= target.width / 8 ||
        y < 0 || y >= target.height || row < 0 || row >= 64 ||
        color < 0 || color > 15) return 0U;
    const int xStart = (xBytes +
        Pc98ProfileStatusLayout::genericLampOffsetBytes) *
        kPc98GraphBytePixelWidth;
    const int yStart = y +
        Pc98ProfileStatusLayout::graphTopInsetScanlines +
        row * Pc98ProfileStatusLayout::graphRowHeightScanlines +
        Pc98ProfileStatusLayout::genericLampOffsetScanlines;
    std::size_t changed = 0U;
    for (int dy = 0;
         dy < Pc98ProfileStatusLayout::genericLampHeightScanlines; ++dy) {
        for (int dx = 0;
             dx < Pc98ProfileStatusLayout::genericLampWidthBytes *
                      kPc98GraphBytePixelWidth;
             ++dx) {
            changed += putPixel(target, xStart + dx, yStart + dy, color)
                ? 1U : 0U;
        }
    }
    if (changed != 0U) {
        target.active = true;
        target.resource = "WIDGRAP/WID_FLAME_GRP_ONOFF";
        target.sourceScript = sourceScript;
        target.sourceLine = sourceLine;
    }
    return changed;
}

Pc98VtxRasterResult Pc98VideoGraph::rasterizeName(
    RetailBackgroundState& target, const Pc98GlyphAtlas* atlas,
    std::string_view text, int xBytes, int y, int color, int sizeMode,
    std::string_view sourceScript, std::size_t sourceLine) {
    Pc98VtxRasterResult result;
    if (!validTarget(target) || xBytes < 0 || xBytes >= 80 || y < 0 ||
        y >= target.height) {
        result.diagnostic = "PC-98 graph name destination is outside VRAM";
        return result;
    }
    const Pc98ByteRect clip{Pc98ByteX{static_cast<std::uint32_t>(xBytes)},
                            static_cast<std::uint32_t>(y),
                            static_cast<std::uint32_t>(80 - xBytes),
                            static_cast<std::uint32_t>(target.height - y)};
    result = Pc98VideoWid::rasterizeVtxText(
        target, atlas, text, clip, xBytes, y, sizeMode,
        static_cast<std::uint8_t>(std::clamp(color, 0, 15)),
        16, 1, false, true, false);
    if (result.success) {
        target.resource = "WIDGRAP/GR_F_NAME";
        target.sourceScript = sourceScript;
        target.sourceLine = sourceLine;
    }
    return result;
}

std::size_t Pc98VideoGraph::rasterizeIcon(
    RetailBackgroundState& target, const Pc98ItemIconImage& icon,
    int xBytes, int y, std::string_view sourceScript,
    std::size_t sourceLine) {
    if (!validTarget(target) || icon.width <= 0 || icon.height <= 0 ||
        icon.indexedPixels.size() != static_cast<std::size_t>(icon.width) *
                                        static_cast<std::size_t>(icon.height) ||
        icon.alpha.size() != icon.indexedPixels.size()) return 0U;
    const auto left = static_cast<std::int64_t>(xBytes) * 8;
    std::size_t changed = 0U;
    for (int iy = 0; iy < icon.height; ++iy) {
        const auto py = static_cast<std::int64_t>(y) + iy;
        if (py < 0 || py >= target.height) continue;
        for (int ix = 0; ix < icon.width; ++ix) {
            const auto source = static_cast<std::size_t>(iy) *
                                    static_cast<std::size_t>(icon.width) +
                                static_cast<std::size_t>(ix);
            if (icon.alpha[source] == 0U) continue;
            const auto px = left + ix;
            if (px < 0 || px >= target.width) continue;
            putPixel(target, static_cast<int>(px), static_cast<int>(py),
                     icon.indexedPixels[source]);
            ++changed;
        }
    }
    if (changed != 0U) {
        target.active = true;
        target.resource = "WIDGRAP/PRICON";
        target.sourceScript = sourceScript;
        target.sourceLine = sourceLine;
    }
    return changed;
}

std::size_t Pc98VideoGraph::rasterizeTournament(
    RetailBackgroundState& target, const RetailTournamentState& tournament,
    const std::array<std::array<std::uint8_t, 16>, 4>& attributes,
    const Pc98GlyphAtlas* /*atlas*/, const Pc98VisualCatalog* /*visuals*/,
    std::string_view sourceScript, std::size_t sourceLine,
    std::string& /*diagnostic*/) {
    if (!tournament.active || !validTarget(target)) return 0U;
    std::size_t touched = 0U;
    const auto before = target.indexedPixels;
    // ELE_ALL_PLOT draws all OFF elements across all levels first, then
    // all ON elements. White borders belong to op13; name cells to op3.
    for (int active : {0, 1}) {
        for (int round = 1; round <= 4; ++round) {
            const auto count = Pc98TournamentLayout::elementCount(round);
            const auto& roundAttributes = attributes[static_cast<std::size_t>(round - 1)];
            for (int index = 0; index < count; ++index) {
                if ((roundAttributes[static_cast<std::size_t>(index)] != 0U) !=
                    (active != 0)) continue;
                const auto element = Pc98TournamentLayout::graphElement(round, index);
                const int color = active != 0
                    ? Pc98TournamentLayout::pathActiveColorIndex
                    : Pc98TournamentLayout::pathInactiveColorIndex;
                for (int point = 0; point + 1 < element.pointCount; ++point) {
                    drawTournamentSegment(
                        target, element.points[static_cast<std::size_t>(point)],
                        element.points[static_cast<std::size_t>(point + 1)],
                        color, false);
                }
            }
        }
    }
    if (target.indexedPixels.size() == before.size()) {
        for (std::size_t index = 0; index < before.size(); ++index)
            if (before[index] != target.indexedPixels[index]) ++touched;
    }
    target.active = true;
    target.resource = "WIDTOUR/WWTOUR";
    target.sourceScript = sourceScript;
    target.sourceLine = sourceLine;
    return touched;
}

std::size_t Pc98VideoGraph::rasterizeTournamentEntryName(
    RetailBackgroundState& target, const RetailTournamentState& tournament,
    int entryNumber, const Pc98GlyphAtlas* atlas,
    const Pc98VisualCatalog* visuals, std::string_view sourceScript,
    std::size_t sourceLine, std::string& diagnostic) {
    if (!validTarget(target) || entryNumber < 1 ||
        entryNumber > Pc98TournamentLayout::entryCount) {
        return 0U;
    }
    const auto before = target.indexedPixels;
    drawTournamentEntryName(target, tournament, entryNumber, atlas, visuals,
                            diagnostic);
    std::size_t touched = 0U;
    for (std::size_t index = 0; index < before.size(); ++index) {
        if (before[index] != target.indexedPixels[index]) ++touched;
    }
    target.active = true;
    target.resource = "WIDTOUR/WWTOUR";
    target.sourceScript = sourceScript;
    target.sourceLine = sourceLine;
    return touched;
}

std::size_t Pc98VideoGraph::rasterizeTournamentDecorations(
    RetailBackgroundState& target, std::string_view sourceScript,
    std::size_t sourceLine) {
    if (!validTarget(target)) return 0U;
    const auto before = target.indexedPixels;
    for (int round = 1; round <= 4; ++round) {
        const auto count = Pc98TournamentLayout::elementCount(round);
        for (int index = 0; index < count; ++index) {
            const auto element = Pc98TournamentLayout::graphElement(round, index);
            for (int point = 0; point + 1 < element.pointCount; ++point) {
                drawTournamentSegment(
                    target, element.points[static_cast<std::size_t>(point)],
                    element.points[static_cast<std::size_t>(point + 1)],
                    Pc98TournamentLayout::frameHighlightColorIndex, true);
            }
        }
    }
    std::size_t touched = 0U;
    for (std::size_t index = 0; index < before.size(); ++index) {
        if (before[index] != target.indexedPixels[index]) ++touched;
    }
    target.active = true;
    target.resource = "WIDTOUR/WWTOUR";
    target.sourceScript = sourceScript;
    target.sourceLine = sourceLine;
    return touched;
}

std::size_t Pc98VideoGraph::rasterizeTournamentShockPhase(
    RetailBackgroundState& target, int leftSlot, int rightSlot,
    std::string_view sourceScript, std::size_t sourceLine) {
    if (!validTarget(target) || leftSlot < 1 || leftSlot > 16 ||
        rightSlot < 1 || rightSlot > 16) {
        return 0U;
    }
    const auto invertBox = [&target](int entryNumber) {
        const auto origin = Pc98TournamentLayout::entryBoxOrigin(entryNumber);
        const int left = tournamentPixelX(origin.xBytes);
        const int top = origin.yScanline + 2;
        const int right = left + Pc98TournamentLayout::entryBoxPixelWidth();
        const int bottom = top + Pc98TournamentLayout::entryBoxHeightScanlines;
        std::size_t changed = 0U;
        for (int y = top; y < bottom; ++y) {
            if (y < 0 || y >= target.height) continue;
            for (int x = left; x < right; ++x) {
                if (x < 0 || x >= target.width) continue;
                const auto offset = static_cast<std::size_t>(y) *
                                        static_cast<std::size_t>(target.width) +
                                    static_cast<std::size_t>(x);
                target.indexedPixels[offset] ^= 0x0fU;
                ++changed;
            }
        }
        return changed;
    };

    const auto changed = invertBox(leftSlot) + invertBox(rightSlot);
    if (changed != 0U) {
        target.active = true;
        target.resource = "WIDTOUR/WWTOUR";
        target.sourceScript = sourceScript;
        target.sourceLine = sourceLine;
    }
    return changed;
}

} // namespace pm2
