#pragma once

#include "pm2/canonical_geometry.hpp"
#include "pm2/pc98_geometry.hpp"

#include <algorithm>
#include <array>
#include <string_view>

namespace pm2 {

enum class Pc98CoordinateDomain {
    Pixel,
    Graph,
    ByteColumn,
    TextCell,
    Scanline,
    Window,
    Tile,
    Map,
    SpriteAnchor,
    // WIDSLCT WID1X/Y: x uses graph byte-columns, y uses scanlines.
    Selector,
};

struct Pc98Anchor {
    int x{};
    int y{};
    Pc98CoordinateDomain domain{Pc98CoordinateDomain::Pixel};
    bool operator==(const Pc98Anchor&) const = default;
};

inline constexpr int kPc98GraphBytePixelWidth =
    Pm2CanonicalGeometry::pc98GraphBytePixelWidth;
inline constexpr int kPc98GraphicsPlaneHeight =
    Pm2CanonicalGeometry::pc98GraphicsPlaneHeight;

// KOSO4/WIDTEXT.ASM WID_TEXT_LOCATE and TEXT_STYLE_01..19 cursor anchors.
inline constexpr int kPc98LocatedTextXOffsetBytes = 1;
inline constexpr int kPc98LocatedTextYOffsetScanlines = 8;
inline constexpr int kPc98ProfileTextXOffsetBytes = 3;
inline constexpr int kPc98ProfileTextYOffsetScanlines = 12;
inline constexpr int kPc98DefaultText12YOffsetScanlines = 2;
inline constexpr int kPc98DefaultText19XOffsetBytes = 2;
inline constexpr int kPc98DebugTextDefaultXBytes = 1;
inline constexpr int kPc98DebugTextDefaultYScanlines = 406;
inline constexpr int kPc98StandardTextLineStepScanlines = 22;
inline constexpr int kPc98DebugTextLineStepScanlines = 16;

// KOSO4/WIDSLCT.ASM WORD_HIGHT source default used for text selector rows.
inline constexpr int kPc98SelectorTextOffsetXBytes = 1;  // WIDMOFSX
inline constexpr int kPc98SelectorTextOffsetYScanlines = 16; // WIDMOFSY
inline constexpr int kPc98SelectorRowStepScanlines = 20;
inline constexpr Pc98Anchor kPc98InitialDialogSelector{
    35, 160, Pc98CoordinateDomain::Selector}; // WID1X/Y_INIT

constexpr int projectPc98GraphByteX(int byteColumn) noexcept {
    // G1 source-unit boundary: X is *graph bytes*, never an already-scaled
    // pixel coordinate. This conversion is applied exactly once.
    return pc98geom::pixelX(pc98geom::GraphByteX{byteColumn}).value;
}

struct Pc98GraphByteScanlineAnchor {
    int xBytes{};
    int yScanline{};
    bool operator==(const Pc98GraphByteScanlineAnchor&) const = default;
};

struct Pc98MainCommandHitBox {
    int leftByte{};
    int topScanline{};
    int rightByte{};
    int bottomScanline{};

    constexpr bool contains(int xByte, int yScanline) const noexcept {
        return xByte >= leftByte && xByte <= rightByte &&
               yScanline >= topScanline && yScanline <= bottomScanline;
    }
};

// PC-98 KOSO11/WIDCMND.ASM TBL_CMND_AREA/TBL_CMND_XY. The mouse areas are
// expressed relative to the WIDCMND window in graph-byte columns and
// scanlines. AREA_CHECK's CMP/JG and CMP/JL sequence makes every endpoint
// inclusive; hitTestLogicalPixel performs the host pixel-to-byte projection.
struct Pc98MainCommandLayout {
    inline static constexpr Pc98GraphByteScanlineAnchor windowOrigin{60, 175};
    inline static constexpr int windowWidthBytes = 20;
    inline static constexpr int windowHeightScanlines = 160;
    inline static constexpr std::array<Pc98GraphByteScanlineAnchor, 9>
        cursorAnchors{{
            {0, 67}, {0, 0}, {5, 0}, {10, 0}, {15, 0},
            {0, 32}, {5, 32}, {10, 32}, {15, 32}}};
    inline static constexpr std::array<Pc98MainCommandHitBox, 9> hitBoxes{{
        {1, 70, 19, 98},
        {1, 5, 4, 33},
        {6, 5, 9, 33},
        {11, 5, 14, 33},
        {16, 5, 19, 33},
        {1, 37, 4, 65},
        {6, 37, 9, 65},
        {11, 37, 14, 65},
        {16, 37, 19, 65},
    }};

    // Single canonical pixel rectangle for the WIDCMND source hit region.
    // Rendering, focus, and pointer hit testing must all consume this value.
    static constexpr Pm2CanonicalRect canonicalBounds(
        std::size_t index) noexcept {
        if (index >= hitBoxes.size()) return {};
        const auto& source = hitBoxes[index];
        return Pm2CanonicalGeometry::fromPc98InclusiveBounds(
            windowOrigin.xBytes + source.leftByte,
            windowOrigin.yScanline + source.topScanline,
            windowOrigin.xBytes + source.rightByte,
            windowOrigin.yScanline + source.bottomScanline);
    }

    static constexpr int hitTestLogicalPixel(int xPixels,
                                             int yScanline) noexcept {
        for (std::size_t index = 0; index < hitBoxes.size(); ++index) {
            if (canonicalBounds(index).contains(xPixels, yScanline)) {
                return static_cast<int>(index);
            }
        }
        return -1;
    }
};

// KOSO4/WIDSLCT.ASM option rows. WINDOW_ALOC/TANGO_LEN sets one WORD_LENGTH
// from the longest option; WIDLOCATE uses that same width for every mouse row.
struct Pc98SelectorLayout {
    inline static constexpr int textOffsetXBytes =
        kPc98SelectorTextOffsetXBytes;
    inline static constexpr int textOffsetYScanlines =
        kPc98SelectorTextOffsetYScanlines;
    inline static constexpr int rowStepScanlines =
        kPc98SelectorRowStepScanlines;
    // WIDSLCT.ASM WORD_MINI_LEN=4*2 initializes TANGO_MAXLEN in graph bytes.
    inline static constexpr int minimumOptionWidthBytes = 8;
    // WIDSLCT.ASM sets WIDMSIZY from WORD_HIGHT=20 for its source mouse box.
    inline static constexpr int optionHitHeightScanlines = 20;
    // WIDMMGEY = 5 + 16 - 4 in WIDSLCT.ASM.
    inline static constexpr int windowBottomMarginScanlines = 17;

    static constexpr Pc98GraphByteScanlineAnchor textOrigin(
        Pc98Anchor selectorOrigin) noexcept {
        if (selectorOrigin.domain != Pc98CoordinateDomain::Selector)
            return {-1, -1};
        return {selectorOrigin.x + textOffsetXBytes,
                selectorOrigin.y + textOffsetYScanlines};
    }

    static constexpr Pc98GraphByteScanlineAnchor optionOrigin(
        Pc98Anchor selectorOrigin, int optionIndex) noexcept {
        auto origin = textOrigin(selectorOrigin);
        if (origin.xBytes < 0 || optionIndex < 0) return {-1, -1};
        origin.yScanline += optionIndex * rowStepScanlines;
        return origin;
    }

    static constexpr int hitTestChoice(int mouseXPixels, int mouseYScanline,
                                       Pc98Anchor selectorOrigin,
                                       const int* optionWidthsPixels,
                                       int optionCount,
                                       int hitHeightScanlines) noexcept {
        if (mouseXPixels < 0 || mouseYScanline < 0 ||
            selectorOrigin.domain != Pc98CoordinateDomain::Selector ||
            optionWidthsPixels == nullptr || optionCount <= 0 ||
            hitHeightScanlines <= 0)
            return -1;
        const auto origin = textOrigin(selectorOrigin);
        const int x1 = projectPc98GraphByteX(origin.xBytes);
        if (mouseXPixels < x1) return -1;
        int sharedOptionWidth = 0;
        for (int option = 0; option < optionCount; ++option)
            sharedOptionWidth = std::max(sharedOptionWidth,
                                         optionWidthsPixels[option]);
        for (int option = 0; option < optionCount; ++option) {
            const auto row = optionOrigin(selectorOrigin, option);
            if (sharedOptionWidth > 0 &&
                mouseXPixels < x1 + sharedOptionWidth &&
                mouseYScanline >= row.yScanline &&
                mouseYScanline < row.yScanline + hitHeightScanlines) return option;
        }
        return -1;
    }
};

// PC-98 KOSO4/WIDSCHED.ASM and PICTUER.ASM schedule geometry. These are
// absolute graph-byte/scanline coordinates on the 640x400 source plane; the
// schedule WID is an overlay on the current MainRoom.
struct Pc98ScheduleLayout {
    inline static constexpr Pc98GraphByteScanlineAnchor frameOrigin{1, 8};
    inline static constexpr int frameWidthBytes = 30;
    inline static constexpr int frameHeightScanlines = 240;
    // PICTUER.ASM PT_SCHED_YEAR/MONTH add these offsets to PT_SCHED_LOC's
    // WIDSCHED.ASM frame origin. WD_DAY_YEAR_X/MONTH_X are legacy table data;
    // the live renderer calls below are the active placement authority.
    inline static constexpr Pc98GraphByteScanlineAnchor year{
        frameOrigin.xBytes + 9, frameOrigin.yScanline + 8};
    inline static constexpr Pc98GraphByteScanlineAnchor month{
        frameOrigin.xBytes + 15, frameOrigin.yScanline + 8};
    inline static constexpr Pc98GraphByteScanlineAnchor firstDayCell{2, 48};
    inline static constexpr int weekdayCount = 7;
    inline static constexpr int dayColumnStepBytes = 4;
    inline static constexpr int dayRowStepScanlines = 32;
    inline static constexpr int dayNumberOffsetBytes = 2;
    inline static constexpr int dayNumberOffsetScanlines = 14;

    static constexpr Pc98GraphByteScanlineAnchor dayCell(
        int day, int startDay, int startWeek) noexcept {
        if (day < startDay || startWeek < 0 || startWeek >= weekdayCount) {
            return {-1, -1};
        }
        const int offset = day - startDay + startWeek;
        return {firstDayCell.xBytes +
                    (offset % weekdayCount) * dayColumnStepBytes,
                firstDayCell.yScanline +
                    (offset / weekdayCount) * dayRowStepScanlines};
    }

    static constexpr Pc98GraphByteScanlineAnchor dayNumber(
        int day, int startDay, int startWeek) noexcept {
        auto cell = dayCell(day, startDay, startWeek);
        if (cell.xBytes < 0) return cell;
        cell.xBytes += dayNumberOffsetBytes;
        cell.yScanline += dayNumberOffsetScanlines;
        return cell;
    }

    static constexpr int visibleRows(int startDay, int startWeek,
                                     int endDay) noexcept {
        if (startDay < 1 || startWeek < 0 || startWeek >= weekdayCount ||
            endDay < startDay) {
            return 0;
        }
        return (startWeek + endDay - startDay + weekdayCount) /
               weekdayCount;
    }
};

struct Pc98PixelAnchor {
    int x{};
    int y{};
};

// KOSOTXT2/EEWK01.TXT..EEWK06.TXT *PICWORKING copies its 40x400
// PC-98 picture plane with PIC(13,0,0,20,0,40,400): graph-byte column 20,
// scanline 0, extent 40 graph bytes x 400 scanlines.
struct Pc98EndingLayout {
    inline static constexpr Pc98GraphByteScanlineAnchor workPictureSource{0, 0};
    inline static constexpr Pc98GraphByteScanlineAnchor workPictureDestination{
        20, 0};
    inline static constexpr int workPictureWidthBytes = 40;
    inline static constexpr int workPictureHeightScanlines = 400;

    static constexpr Pc98PixelAnchor workPicturePixelOrigin() noexcept {
        return {projectPc98GraphByteX(workPictureDestination.xBytes),
                workPictureDestination.yScanline};
    }

    static constexpr Pc98PixelAnchor workPicturePixelExtent() noexcept {
        return {projectPc98GraphByteX(workPictureWidthBytes),
                workPictureHeightScanlines};
    }
};

// Q20-19 source geometry from KOSO11/WIDDATSL.ASM (WD_INI_*,
// KOUMOKU_HYO, SIDEMENU_HYO, CURSOLE_XY/PAT and CUR_AREA_XY) and
// KOSOTEXT/SCNSYUGO.TXT (PARC(2,6/8/9), TXLC/TXOPEN, SLCPOS(6,48,180)).
// Frame/text/selector x uses graph byte-columns, while its y values use
// scanlines. The main table's grid is already specified in PC-98 pixels.
struct Pc98SaveLoadLayout {
    enum class TextField { Number, Date, Name };

    inline static constexpr Pc98GraphByteScanlineAnchor mainFrameOrigin{1, 146};
    inline static constexpr int mainFrameWidthBytes = 45; // WD_INI_XL
    inline static constexpr int mainFrameHeightScanlines = 251; // WD_INI_YL
    inline static constexpr Pc98GraphByteScanlineAnchor sideFrameOrigin{47, 146};
    inline static constexpr int sideFrameWidthBytes = 16; // WD_INI_SD_XL
    inline static constexpr int sideFrameHeightScanlines = 49; // 1*20+29

    inline static constexpr Pc98PixelAnchor mainGridOrigin{20, 158};
    inline static constexpr int mainGridWidthPixels = 334; // 294+40
    inline static constexpr int mainRowCount = 10; // INI_LINE_KOMOKU
    inline static constexpr int mainRowStepScanlines = 20;
    inline static constexpr int mainHorizontalLineCount = 12; // 10+2
    inline static constexpr int mainVerticalOffsetsPixels[4]{-3, 40, 164, 333};
    inline static constexpr int mainVerticalStartOffsetScanlines = 1;
    inline static constexpr int mainVerticalEndOffsetScanlines = 222;
    inline static constexpr int mainLineColors[4]{4, 15, 8, 4};
    inline static constexpr int cursorOffsetYScanlines = 10; // WD_INI_CUROF_Y

    inline static constexpr int headerXBytes = 3; // WINDOW_X1+WD_INI_OFS_X
    inline static constexpr int headerYScanlines = 162; // WINDOW_Y1+WD_INI_OFS_Y
    inline static constexpr Pc98GraphByteScanlineAnchor headerOrigin{
        headerXBytes, headerYScanlines};
    inline static constexpr int numberOffsetBytes = 0;
    inline static constexpr int dateOffsetBytes = 5;
    inline static constexpr int nameOffsetBytes = 21;
    inline static constexpr int rowTextOffsetScanlines = 16;

    inline static constexpr int mainCursorXBytes = 2; // WINDOW_X1+WD_INI_CUROF_X
    inline static constexpr int mainCursorWidthPixels = 343; // 294+49
    inline static constexpr int mainCursorHeightScanlines = 24;
    inline static constexpr int cursorHighlightColorIndex = 14;
    inline static constexpr int cursorColorIndex = 3;
    inline static constexpr int cursorShadowColorIndex = 4;

    inline static constexpr Pc98GraphByteScanlineAnchor cancelCursorAnchor{48, 156};
    inline static constexpr int cancelCursorWidthPixels = 112;
    inline static constexpr int cancelCursorHeightScanlines = 24;
    inline static constexpr Pc98GraphByteScanlineAnchor cancelTextAnchor{49, 162};
    inline static constexpr Pc98PixelAnchor sideGridOrigin{387, 159};
    inline static constexpr int sideGridWidthPixels = 105;
    inline static constexpr int sideRowStepScanlines = 20;
    inline static constexpr int sideLineColorIndex = 4;
    inline static constexpr int sideVerticalEndExtensionScanlines = 2;
    inline static constexpr int sideFrameBottomPaddingScanlines = 29;
    inline static constexpr int sideCursorAreaWidthBytes = 15;
    inline static constexpr int mainCursorAreaWidthBytes = 42;
    inline static constexpr int cursorAreaHeightScanlines = 20;
    inline static constexpr int mainCursorAreaXBytes = 3; // 1+2
    inline static constexpr int sideCursorAreaXBytes = 49; // 47+2
    inline static constexpr int textGlyphColorIndex = 1; // CHR_COLOR

    inline static constexpr int selectorTextOffsetBytes =
        Pc98SelectorLayout::textOffsetXBytes;
    inline static constexpr int selectorTextOffsetScanlines =
        Pc98SelectorLayout::textOffsetYScanlines;
    inline static constexpr int selectorRowStepScanlines =
        Pc98SelectorLayout::rowStepScanlines;

    static constexpr Pc98GraphByteScanlineAnchor slotTextOrigin(
        int slotNumber, TextField field) noexcept {
        if (slotNumber < 1 || slotNumber > mainRowCount) return {};
        int offset = numberOffsetBytes;
        if (field == TextField::Date) offset = dateOffsetBytes;
        if (field == TextField::Name) offset = nameOffsetBytes;
        return {headerXBytes + offset,
                mainFrameOrigin.yScanline +
                    slotNumber * mainRowStepScanlines + rowTextOffsetScanlines};
    }

    static constexpr Pc98GraphByteScanlineAnchor slotCursorOrigin(
        int slotNumber) noexcept {
        if (slotNumber < 1 || slotNumber > mainRowCount) return {};
        return {mainCursorXBytes,
                mainFrameOrigin.yScanline +
                    slotNumber * mainRowStepScanlines + cursorOffsetYScanlines};
    }

    static constexpr Pc98GraphByteScanlineAnchor cancelCursorOrigin() noexcept {
        return cancelCursorAnchor;
    }

    static constexpr Pc98GraphByteScanlineAnchor cancelTextOrigin() noexcept {
        return cancelTextAnchor;
    }

    static constexpr int maxSideMenuLines = 11;
    static constexpr Pc98GraphByteScanlineAnchor sideTextOrigin(int slot) noexcept { return {49,162+(slot-11)*20}; }
    static constexpr Pc98GraphByteScanlineAnchor sideCursorOrigin(int slot) noexcept { return {48,156+(slot-11)*20}; }
    static constexpr int sideVerticalHeight(int sideMenuLines) noexcept {
        return sideMenuLines <= 0 ? 0
            : sideMenuLines * sideRowStepScanlines +
                  sideVerticalEndExtensionScanlines;
    }

    static constexpr int sideFrameHeight(int sideMenuLines) noexcept {
        return sideMenuLines <= 0 ? 0
            : sideMenuLines * sideRowStepScanlines +
                  sideFrameBottomPaddingScanlines;
    }

    static constexpr int sideHorizontalLineCount(int sideMenuLines) noexcept {
        return sideMenuLines <= 0 ? 0 : sideMenuLines + 1;
    }

    // Mirror WIDDATSL's AREA_CHECK: source X is a byte-column, source Y is a
    // scanline, and x2/y2 (origin+size-1) are inclusive bounds.
    static constexpr int hitTest(int mouseXPixels, int mouseYScanline,
                                 int sideMenuLines) noexcept {
        if (mouseXPixels < 0 || mouseYScanline < 0) return -1;
        const int xBytes = mouseXPixels / kPc98GraphBytePixelWidth;
        for (int slot = 1; slot <= mainRowCount; ++slot) {
            const int x1 = mainCursorAreaXBytes;
            const int x2 = x1 + mainCursorAreaWidthBytes - 1;
            const int y1 = mainFrameOrigin.yScanline +
                           slot * mainRowStepScanlines + rowTextOffsetScanlines;
            const int y2 = y1 + cursorAreaHeightScanlines - 1;
            if (xBytes >= x1 && xBytes <= x2 &&
                mouseYScanline >= y1 && mouseYScanline <= y2) return slot;
        }
        for (int row=0; row<sideMenuLines && row<maxSideMenuLines; ++row) {
            const int x1 = sideCursorAreaXBytes;
            const int x2 = x1 + sideCursorAreaWidthBytes - 1;
            const int y1 = mainFrameOrigin.yScanline +
                           rowTextOffsetScanlines+row*sideRowStepScanlines;
            const int y2 = y1 + cursorAreaHeightScanlines - 1;
            if (xBytes >= x1 && xBytes <= x2 &&
                mouseYScanline >= y1 && mouseYScanline <= y2) return 11+row;
        }
        return -1;
    }

    static constexpr int hitTestChoice(int mouseXPixels, int mouseYScanline,
                                       Pc98Anchor selectorOrigin,
                                       const int* optionWidthsPixels,
                                       int optionCount,
                                       int glyphHeight) noexcept {
        return Pc98SelectorLayout::hitTestChoice(
            mouseXPixels, mouseYScanline, selectorOrigin, optionWidthsPixels,
            optionCount, glyphHeight);
    }
};

// KOSO7/VIEWMAP.ASM field viewport. VIEW_LOC_X is a graph byte-column;
// VIEW_LOC_Y is a scanline. VIEW_D_ALL multiplies the row by ARAVRM[8]
// (bytes per scanline), then adds VIEW_LOC_X. PUT_CHIP writes 16×16 pixels.
struct Pc98MushaLayout {
    inline static constexpr int viewLocateXBytes = 8;
    inline static constexpr int viewLocateYScanlines = 8;
    inline static constexpr int viewSizeTilesX = 28;
    inline static constexpr int viewSizeTilesY = 24;
    inline static constexpr int tileSizePixels = 16;
    inline static constexpr int upperRightCutoutRows = 5 + 3;
    inline static constexpr int upperRightCutoutFromColumn = 27;

    static constexpr Pc98PixelAnchor screenTileAnchor(int tileX,
                                                       int tileY) noexcept {
        return {projectPc98GraphByteX(viewLocateXBytes) +
                    tileX * tileSizePixels,
                viewLocateYScanlines + tileY * tileSizePixels};
    }

    static constexpr int columnsOnViewRow(int tileY) noexcept {
        return tileY < upperRightCutoutRows
                   ? upperRightCutoutFromColumn
                   : viewSizeTilesX;
    }
};

struct Pc98TournamentGraphPoint {
    int x{};
    int y{};
};

struct Pc98TournamentElement {
    std::array<Pc98TournamentGraphPoint, 3> points{};
    int pointCount{};
};

// Q20-18 source anchors from KOSOTEXT/RPGMEN.TXT and RPGMNS.TXT, plus
// KOSO/BBCTOOL.ASM and KOSO4/WIDSLCT.ASM. Graph x uses byte-columns; graph y
// uses scanlines. GR_F selects an 80x80 retail battle cell. The SLCPOS value
// is a selector byte-column/scanline pair, separate from text coordinates.
struct Pc98BattleLayout {
    inline static constexpr int actorCellWidthPixels = 80;
    inline static constexpr int actorCellHeightPixels = 80;
    inline static constexpr Pc98GraphByteScanlineAnchor enemyActor{10, 126};
    inline static constexpr Pc98GraphByteScanlineAnchor daughterActor{55, 126};
    inline static constexpr Pc98GraphByteScanlineAnchor enemyName{1, 248};
    inline static constexpr Pc98GraphByteScanlineAnchor daughterName{55, 248};
    inline static constexpr Pc98GraphByteScanlineAnchor enemyStats{1, 286};
    inline static constexpr Pc98GraphByteScanlineAnchor daughterStats{55, 286};
    inline static constexpr int enemyGraphHandle = 2; // GRPOPEN(1,2)
    inline static constexpr int daughterGraphHandle = 3; // GRPOPEN(1,3)
    inline static constexpr Pc98GraphByteScanlineAnchor messageFrame{26, 284};
    inline static constexpr Pc98GraphByteScanlineAnchor messageText{27, 292};
    inline static constexpr Pc98Anchor actionSelectorOrigin{
        66, 160, Pc98CoordinateDomain::Selector}; // SLCPOS(2), SLCRPG_WID2X/Y
    inline static constexpr int itemCellWidthBytes = 19; // WDT1_SIZ_X
    inline static constexpr int itemCellHeightScanlines = 62; // WDT1_SIZ_Y
    inline static constexpr Pc98GraphByteScanlineAnchor itemIconOffset{1, 5};
    inline static constexpr Pc98GraphByteScanlineAnchor itemNameOffset{5, 5};
    inline static constexpr Pc98GraphByteScanlineAnchor itemGoldOffset{5, 23};
    inline static constexpr int itemSelectorBorderColorIndex = 15;
};

// Q20-16 source geometry from KOSO4/WIDTOUR.ASM (TR_BOX_*, ELE_* and
// PLOT_LINE) plus KOSO4/WIDFREAM.ASM (WID_FLAME_TOUR_NAME/WID_GAWA_1T).
// Entrant boxes use graph-byte x and scanline y. ELE_* line points use the
// source 8-pixel graph grid; PLOT_LINE explicitly multiplies both axes by 8.
struct Pc98TournamentLayout {
    inline static constexpr int entryCount = 16;
    inline static constexpr int entriesPerSide = 8;
    inline static constexpr int entryBoxWidthBytes = 22; // TR_BOX_XL=10*2+2
    inline static constexpr int entryBoxHeightScanlines = 24; // TR_BOX_YL
    inline static constexpr Pc98GraphByteScanlineAnchor entryNameOffset{
        1, 4}; // GR_N_XX / GR_N_YY
    inline static constexpr int entryNameSizeMode = 0; // NAM_TXTSIZ
    inline static constexpr int entryNameWinnerColorIndex = 15;
    inline static constexpr int entryNameLoserColorIndex = 9;
    inline static constexpr int frameHighlightColorIndex = 15;
    inline static constexpr int frameDarkColorIndex = 7;
    inline static constexpr int pathActiveColorIndex = 10; // ELE_RED_COL1
    inline static constexpr int pathInactiveColorIndex = 6; // ELE_GREY_COL1
    inline static constexpr int lineWidthScanlines = 3;
    inline static constexpr int lineStartInset = 1;
    inline static constexpr int decorativeLineWidthScanlines = 7;
    inline static constexpr int decorativeHorizontalInset = 3;
    inline static constexpr int decorativeVerticalStartInset = 3;
    inline static constexpr int decorativeVerticalEndExtension = 3;

    static constexpr Pc98GraphByteScanlineAnchor entryBoxOrigin(
        int entryNumber) noexcept {
        if (entryNumber < 1 || entryNumber > entryCount) return {};
        const int index = entryNumber - 1;
        return {index < entriesPerSide ? 2 : 56,
                16 + (index % entriesPerSide) * 32};
    }

    static constexpr int entryBoxPixelWidth() noexcept {
        return entryBoxWidthBytes * kPc98GraphBytePixelWidth;
    }

    static constexpr int elementCount(int round) noexcept {
        switch (round) {
        case 1: return 16;
        case 2: return 8;
        case 3: return 4;
        case 4: return 1;
        default: return 0;
        }
    }

    // Each generated three-point polyline is a direct transcription of the
    // corresponding ELE_* entry: two PC-98 source line segments.
    static constexpr Pc98TournamentElement graphElement(
        int round, int elementIndex) noexcept {
        if (elementIndex < 0 || elementIndex >= elementCount(round)) return {};
        if (round == 1) {
            const int half = elementIndex / 8;
            const int row = elementIndex % 8;
            const int match = row / 2;
            const int competitor = row % 2;
            const int x = half == 0 ? 24 : 56;
            const int joinX = half == 0 ? 28 : 52;
            const int y = 3 + match * 8 + competitor * 4;
            const int joinY = 5 + match * 8;
            return {{{{x, y}, {joinX, y}, {joinX, joinY}}}, 3};
        }
        if (round == 2) {
            const int half = elementIndex / 4;
            const int row = elementIndex % 4;
            const int match = row / 2;
            const int competitor = row % 2;
            const int x = half == 0 ? 28 : 52;
            const int joinX = half == 0 ? 32 : 48;
            const int y = 5 + match * 16 + competitor * 8;
            const int joinY = 9 + match * 16;
            return {{{{x, y}, {joinX, y}, {joinX, joinY}}}, 3};
        }
        if (round == 3) {
            const int half = elementIndex / 2;
            const int competitor = elementIndex % 2;
            const int x = half == 0 ? 32 : 48;
            const int joinX = half == 0 ? 36 : 44;
            const int y = 9 + competitor * 16;
            return {{{{x, y}, {joinX, y}, {joinX, 17}}}, 3};
        }
        return {{{{36, 17}, {44, 17}, {}}}, 2};
    }
};

constexpr Pc98PixelAnchor projectPc98TournamentGraphPoint(
    Pc98TournamentGraphPoint point) noexcept {
    return {point.x * kPc98GraphBytePixelWidth,
            point.y * kPc98GraphBytePixelWidth};
}

// KOSO4/WIDMULT.ASM WID2LOCX/Y and WDT2_SIZ_X/Y. Education/job ITEMSLCT
// types 2 and 3 share this source window grid. x is in graph byte-columns;
// y and cell height are scanlines.
struct Pc98WIDMULTItemLayout {
    // WIDMULT LOC_CHECK compares each mouse offset with WIDAREA_TBLXX/YY
    // using JNBE, so the declared size endpoint is inclusive for hit-testing.
    inline static constexpr int cellWidthBytes = 16;
    inline static constexpr int cellHeightScanlines = 42;
    inline static constexpr int cellHitWidthBytes = cellWidthBytes + 1;
    inline static constexpr int cellHitHeightScanlines =
        cellHeightScanlines + 1;
    inline static constexpr int rowStepScanlines = 48;
    inline static constexpr int leftCellXBytes = 46;
    inline static constexpr int rightCellXBytes = 63;
    // WIDFREAM.ASM WID_FLAME_MULT_TYPE2/3 draws ICON_PUT at +1 byte/+5
    // scanlines and the source name at +6 bytes/+5 scanlines.
    inline static constexpr Pc98GraphByteScanlineAnchor iconOffset{1, 5};
    inline static constexpr Pc98GraphByteScanlineAnchor nameOffset{6, 5};
    // Type 2 displays ITEMID_TBL4 at +6 bytes/+21 scanlines. Its price is
    // moved four graph bytes right when that level/detail string is present.
    inline static constexpr Pc98GraphByteScanlineAnchor detailOffset{6, 21};
    inline static constexpr int priceXBytesWithoutDetail = 6;
    inline static constexpr int priceXBytesWithDetail = 10;
    // WIDFREAM sets GOLDYY to nameY+17 then GOLD_PRINT increments Y once.
    inline static constexpr int priceScanlines = 23;
    // WIDFREAM.ASM W2_COL1..5, loaded by WID_GAWA_2T for the selector frame.
    inline static constexpr int selectorBorderColorIndex = 15;
    inline static constexpr std::array<Pc98GraphByteScanlineAnchor, 16> cells{{
        {46, 204}, {63, 204},
        {46, 252}, {63, 252},
        {46, 300}, {63, 300},
        {46, 156}, {63, 156},
        {46, 108}, {63, 108},
        {46, 60},  {63, 60},
        {46, 12},  {63, 12},
        {46, 348}, {63, 348},
    }};

    // WIDMULT.ASM TYPE2LOCCALC rewrites WID2LOCY for types 2, 3, and 4
    // according to ITEMID_CNT before drawing. Each count band moves the first
    // row up while preserving 48-scanline spacing.
    static constexpr int firstRowYScanline(int itemCount) noexcept {
        if (itemCount <= 6) return 60 + 48 * 3;
        if (itemCount <= 8) return 60 + 48 * 2;
        if (itemCount <= 10) return 60 + 48;
        if (itemCount <= 12) return 60;
        return 12;
    }

    static constexpr Pc98GraphByteScanlineAnchor cellAt(
        int index, int itemCount) noexcept {
        return {index % 2 == 0 ? leftCellXBytes : rightCellXBytes,
                firstRowYScanline(itemCount) +
                    (index / 2) * rowStepScanlines};
    }
    // LOC_XY uses unchecked DS word offsets. The 16-word WID2LOCX
    // table is immediately followed by WID2LOCY, then WID5LOCX/Y.
    // For a full type 2/3 page, control slots 16 and 17 therefore read
    // Y[0/1] as X and the live type-5 coordinates as Y. This deliberately
    // reproduces the source DATA adjacency, not an invented UI position.
    static constexpr Pc98GraphByteScanlineAnchor controlCellAt(
        int slot, int itemCount, int type5X, int type5Y) noexcept {
        if (slot == 16) return {firstRowYScanline(itemCount), type5X};
        if (slot == 17) return {firstRowYScanline(itemCount), type5Y};
        return cellAt(slot,itemCount);
    }

};

// KOSO4/WIDMULT.ASM WID1LOCX/Y, WIDAREA_MAX and WDT1_SIZ_X/Y, plus
// WIDFREAM.ASM WID_FLAME_MULT_TYPE1/TYPE4. The same type-1 cells are used by
// MainLoop inventory ITEMSLCT(1), KAIMONO products, and RPGMEN/RPGMNS tools.
// Coordinates are graph byte-columns and scanlines.
struct Pc98WIDMULTShopLayout {
    inline static constexpr int productCellWidthBytes = 19;
    inline static constexpr int productCellHeightScanlines = 62;
    inline static constexpr int productCellHitWidthBytes =
        productCellWidthBytes + 1;
    inline static constexpr int productCellHitHeightScanlines =
        productCellHeightScanlines + 1;
    inline static constexpr int productMaxVisibleCells = 12;
    inline static constexpr int pageControlCount = 2;
    inline static constexpr int pageControlWidthBytes = 11;
    inline static constexpr int pageControlHeightScanlines = 32;
    inline static constexpr int pageControlLabelOffsetXBytes = 2;
    inline static constexpr int pageControlLabelOffsetYScanlines = 8;
    inline static constexpr int pageControlHitWidthBytes =
        pageControlWidthBytes + 1;
    inline static constexpr int pageControlHitHeightScanlines =
        pageControlHeightScanlines + 1;
    inline static constexpr int cancelControlWidthBytes = 11;
    inline static constexpr int cancelControlHeightScanlines = 32;
    inline static constexpr int cancelControlHitWidthBytes =
        cancelControlWidthBytes + 1;
    inline static constexpr int cancelControlHitHeightScanlines =
        cancelControlHeightScanlines + 1;
    inline static constexpr int pageDownSemanticId = 1'000'000;
    inline static constexpr int pageUpSemanticId = 1'000'001;
    inline static constexpr int cancelSemanticId = 1'000'002;
    inline static constexpr int removeWeaponSemanticId = 1'000'003;
    inline static constexpr int removeArmorSemanticId = 1'000'004;
    inline static constexpr std::array<std::string_view, pageControlCount>
        pageControlLabels{{"\x91\x4f\x82\xc9\x96\xdf\x82\xe9",
                           "\x82\xd9\x82\xa9\x82\xcc\x95\xa8"}};
    // DEFTBL.ASM MSG_EXP00/01 bytes are PC-98 CP932, not UTF-8.
    inline static constexpr std::string_view cancelControlLabel =
        "\x82\xe2\x82\xdf\x82\xe9"; // DEFTBL.ASM MSG_CANCEL
    inline static constexpr int categoryMaxVisibleCells =
        static_cast<int>(Pc98WIDMULTItemLayout::cells.size());
    inline static constexpr int iconOffsetXBytes = 1;
    inline static constexpr int iconOffsetYScanlines = 5;
    inline static constexpr int nameOffsetXBytes = 5;
    inline static constexpr int type4NameOffsetXBytes = 6;
    inline static constexpr int nameOffsetYScanlines = 5;
    inline static constexpr int type4DetailOffsetXBytes = 6;
    inline static constexpr int type4DetailOffsetYScanlines = 21;
    inline static constexpr int goldOffsetXBytes = 5;
    inline static constexpr int goldOffsetYScanlines = 23;
    inline static constexpr int firstParameterLabelOffsetXBytes = 1;
    inline static constexpr int firstParameterValueOffsetXBytes = 3;
    inline static constexpr int secondParameterLabelOffsetXBytes = 8;
    inline static constexpr int secondParameterValueOffsetXBytes = 10;
    inline static constexpr int parameterOffsetYScanlines = 39;
    // WIDFREAM.ASM's type-1 selection frame uses W2_COL1..W2_COL5.
    inline static constexpr int selectionBorderColorIndex = 15;
    inline static constexpr std::array<Pc98GraphByteScanlineAnchor,
                                       productMaxVisibleCells> productCells{{
        {2, 270}, {21, 270}, {40, 270}, {59, 270},
        {2, 332}, {21, 332}, {40, 332}, {59, 332},
        {59, 208}, {59, 146}, {59, 84}, {59, 22},
    }};
    // WID1LOCX/Y slots 12 and 13. WIDOPEN uses slot 12 for cancel when that
    // control is enabled, then advances LOCCOUNT before placing page commands.
    inline static constexpr std::array<Pc98GraphByteScanlineAnchor, 2>
        controlSlots{{{40, 208}, {40, 146}}};

    static constexpr Pc98GraphByteScanlineAnchor cancelControlOrigin() noexcept {
        return {controlSlots[0].xBytes + 5,
                controlSlots[0].yScanline + 6};
    }

    static constexpr Pc98GraphByteScanlineAnchor pageControlOrigin(
        int command, bool cancelEnabled) noexcept {
        const auto base = controlSlots[cancelEnabled ? 1U : 0U];
        return {base.xBytes + 5,
                base.yScanline - 6 + 34 * command};
    }

    static constexpr int pageCount(int itemCount) noexcept {
        return itemCount <= 0 ? 0
            : (itemCount + productMaxVisibleCells - 1) /
                  productMaxVisibleCells;
    }

    static constexpr int normalizedPage(int itemCount, int page) noexcept {
        const int count = pageCount(itemCount);
        return page >= 0 && page < count ? page : 0;
    }

    static constexpr int pageRecordBase(int itemCount, int page) noexcept {
        return normalizedPage(itemCount, page) *
               productMaxVisibleCells;
    }

    static constexpr int visibleRecordCount(int itemCount, int page) noexcept {
        const int remaining = itemCount -
            pageRecordBase(itemCount, page);
        return std::clamp(remaining, 0, productMaxVisibleCells);
    }
};

// KOSO4/WIDMULT.ASM WDT5_SIZ_X/Y and WIDFREAM.ASM
// WID_FLAME_MULT_TYPE1 (ITEMOPEN routes type 5 through this routine).
// The source origin is graph byte-column / scanline; all offsets below are in
// that same domain. PARA_PRINT places its value two byte-columns after label.
struct Pc98ItemPresentationLayout {
    inline static constexpr int windowWidthBytes = 19;
    inline static constexpr int windowHeightScanlines = 62;
    inline static constexpr Pc98GraphByteScanlineAnchor iconOffset{1, 5};
    inline static constexpr Pc98GraphByteScanlineAnchor nameOffset{5, 5};
    inline static constexpr Pc98GraphByteScanlineAnchor goldOffset{5, 23};
    inline static constexpr Pc98GraphByteScanlineAnchor parameter1LabelOffset{1, 39};
    inline static constexpr Pc98GraphByteScanlineAnchor parameter1ValueOffset{3, 39};
    inline static constexpr Pc98GraphByteScanlineAnchor parameter2LabelOffset{8, 39};
    inline static constexpr Pc98GraphByteScanlineAnchor parameter2ValueOffset{10, 39};
    inline static constexpr int textColorIndex = 15;
};

// PC-98 graph WIDs from KOSO4/WIDGRAP.ASM and WIDFREAM.ASM.
// x values are graph byte-columns; y values and all heights are scanlines.
struct Pc98ProfileStatusLayout {
    // WID_PROF_OPEN / PROFLOC / WID_FRAME_PROFONE.
    inline static constexpr int profileFrameWidthBytes = 26;
    inline static constexpr int profileFrameBottomExtraScanlines = 18;
    inline static constexpr int profileRowHeightScanlines = 18;
    inline static constexpr int profileTopInsetScanlines = 10;
    inline static constexpr int profileLeftInsetBytes = 1;
    inline static constexpr int profileValueOffsetBytes = 8;
    inline static constexpr int profileTextColorIndex = 15;

    // WID_PROPR_OPEN / GRPLOC / WID_FRAME_P_PPARA / GRP_DRAW.
    inline static constexpr int proportionFrameWidthBytes = 24;
    inline static constexpr int proportionTopBottomScanlines = 16;
    inline static constexpr int graphRowHeightScanlines = 16;
    inline static constexpr int graphTopInsetScanlines = 8;
    inline static constexpr int graphLeftInsetBytes = 1;
    inline static constexpr int graphTextColorIndex = 15;
    inline static constexpr int proportionValueOffsetBytes = 8;
    inline static constexpr int proportionValueOffsetScanlines = 1;
    inline static constexpr int proportionBarOffsetBytes = 14;
    inline static constexpr int proportionBarWidthBytes = 8;
    inline static constexpr int genericBarOffsetBytes = 11;
    inline static constexpr int genericBarWidthBytes = 11;
    inline static constexpr int genericValueOffsetBytes = 8;
    inline static constexpr int genericValueOffsetScanlines = 1;
    // WIDFREAM.ASM GRPLOC + WID_FLAME_GRP_OFF/ON -> FLAME_GRP_ONOFF.
    inline static constexpr int genericLampOffsetBytes = 9;
    inline static constexpr int genericLampOffsetScanlines = 14;
    inline static constexpr int genericLampWidthBytes = 3;
    inline static constexpr int genericLampHeightScanlines = 2;
    inline static constexpr int genericLampOffColorIndex = 7;
    inline static constexpr int genericLampDownColorIndex = 10;
    inline static constexpr int genericLampUpColorIndex = 13;
    inline static constexpr int graphBarOffsetScanlines = 2;
    inline static constexpr int graphBarHeightPixels = 11;
    inline static constexpr int proportionGraphScale = 400;
    inline static constexpr int genericGraphScale = 10;
    inline static constexpr int graphBarColorIndex = 8;

    // WID_STATUS_OPEN / STATLOC / STATUS_PAR, STATUS_VAL, STATUS_FLAG.
    inline static constexpr int statusFrameWidthBytes = 20;
    inline static constexpr int statusFrameHeightScanlines = 146;
    inline static constexpr int statusRowHeightScanlines = 18;
    inline static constexpr int statusTopInsetScanlines = 10;
    inline static constexpr int statusLeftInsetBytes = 1;
    inline static constexpr int statusPercentValueOffsetBytes = 10;
    inline static constexpr int statusNumericValueOffsetBytes = 9;
    inline static constexpr int statusTextColorIndex = 1;
    inline static constexpr int statusFlagOffColorIndex = 4;

    // WID_FRAME_LONGN and WID_FRAME_ICON_PARA retain their source offsets.
    inline static constexpr int longNameValueOffsetBytes = 15;
    inline static constexpr int iconFrameWidthBytes = 26;
    inline static constexpr int iconRowHeightScanlines = 36;
    inline static constexpr int iconTopInsetScanlines = 10;
    inline static constexpr int iconLeftInsetBytes = 1;
    inline static constexpr int iconRasterOffsetBytes = 4;
    inline static constexpr int iconNameOffsetBytes = 8;
    inline static constexpr int iconHelpOffsetScanlines = 18;
    inline static constexpr int iconLabelOffsetBytes = 0;
};

// KOSO4/WIDGRAP.ASM WID_GOLD_OPEN and WIDFREAM.ASM GOLDLOC /
// WID_FRAME_GOLD_NAME / WID_FRAME_GOLD_GOLD. All x offsets are graph bytes;
// y offsets are scanlines.
struct Pc98GoldGraphLayout {
    inline static constexpr int leftInsetBytes = 2;
    inline static constexpr int valueOffsetBytes = 8;
    inline static constexpr int rowHeightScanlines = 19;
    inline static constexpr int topInsetScanlines = 9;
    inline static constexpr int textColorIndex = 15;
};

// MainRoom coordinates from KOSO4/PICTUER.ASM and KOSO11/WIDCMND.ASM.
// PT1 part metadata describes where pixels live in the decoded source canvas;
// PTX caller coordinates describe where the source routine puts those pixels.
struct Pc98MainRoomLayout {
    // FXCLND.PT1 part: x=0 bytes, y=0, 18 bytes × 80 scanlines.
    inline static constexpr Pc98GraphByteScanlineAnchor calendarFrame{0, 0};
    // PICTUER.ASM PT_PROFILE_FRM passes PROFILE_BASE to PTX. The PT1 part
    // source rectangle is separately retained below as (49,8).
    inline static constexpr Pc98GraphByteScanlineAnchor profileFrame{60, 0};
    inline static constexpr Pc98GraphByteScanlineAnchor profilePartSource{49, 8};
    // MAINLOOP.TXT SHOW_EQUIP: IGRP_X=2, IGRP_Y=70, PRICON(1,1).
    inline static constexpr Pc98GraphByteScanlineAnchor currentEquipmentGraph{2, 70};

    // PICTUER.ASM CLEND_* x values are graph bytes and y values are scanlines.
    inline static constexpr Pc98GraphByteScanlineAnchor calendarYear{7, 8};
    inline static constexpr Pc98GraphByteScanlineAnchor calendarMonth{1, 32};
    inline static constexpr Pc98GraphByteScanlineAnchor calendarWeekday{1, 56};
    inline static constexpr Pc98GraphByteScanlineAnchor calendarDayTwoDigits{9, 32};
    // PT_CLEND_DAY clears the leading tens cell, then advances two graph bytes.
    inline static constexpr Pc98GraphByteScanlineAnchor calendarDayOneDigit{11, 32};

    // All live WIDPROF fields are relative to PICTUER.ASM PROFILE_BASE=(60,0).
    inline static constexpr Pc98GraphByteScanlineAnchor nativeProfileFirstName{
        profileFrame.xBytes + 2, profileFrame.yScanline + 9};
    inline static constexpr Pc98GraphByteScanlineAnchor nativeProfileFamilyName{
        profileFrame.xBytes + 2, profileFrame.yScanline + 26};
    inline static constexpr int nativeProfileNameFieldBytes = 16;
    inline static constexpr Pc98GraphByteScanlineAnchor nativeProfileHealth{
        profileFrame.xBytes + 2, profileFrame.yScanline + 132};
    inline static constexpr Pc98GraphByteScanlineAnchor nativeProfileAge{
        profileFrame.xBytes + 1, profileFrame.yScanline + 64};
    inline static constexpr Pc98GraphByteScanlineAnchor nativeProfileGold{
        profileFrame.xBytes + 10, profileFrame.yScanline + 70};
    inline static constexpr Pc98GraphByteScanlineAnchor nativeProfileGoldUnit{
        profileFrame.xBytes + 17, profileFrame.yScanline + 70};
    inline static constexpr Pc98GraphByteScanlineAnchor nativeProfileIconRow{
        profileFrame.xBytes, profileFrame.yScanline + 93};
    inline static constexpr int nativeProfileIconStepBytes = 4;
    inline static constexpr Pc98GraphByteScanlineAnchor nativeProfileGuardianStar{
        profileFrame.xBytes + 5, profileFrame.yScanline + 54};
    inline static constexpr Pc98GraphByteScanlineAnchor nativeProfileBodySize{
        profileFrame.xBytes + 2, profileFrame.yScanline + 150};
    inline static constexpr std::array<int, 5> nativeProfileBodySizeOffsetBytes{
        0, 4, 9, 12, 15};
    inline static constexpr std::array<int, 5> nativeProfileBodySizeWidths{
        3, 3, 2, 2, 2};
};

// WIDNAME/WIDAGE/WIDBORTH/WIDBLOOD input rectangles. X is measured in
// PC-98 graph-byte columns and Y/height in source scanlines, matching
// hitTestNewGameSetup's existing source coordinate domain.
struct Pc98EntryRect {
    int xBytes{};
    int yScanline{};
    int widthBytes{};
    int heightScanlines{};

    constexpr bool valid() const noexcept {
        return xBytes >= 0 && yScanline >= 0 && widthBytes > 0 &&
               heightScanlines > 0;
    }
};

struct Pc98EntryNameLayout {
    inline static constexpr int promptXByte = 40 - 20;
    inline static constexpr int promptYScanline = 144;
    inline static constexpr int promptTextLine = 1;
    inline static constexpr int firstCharacterButton = 1;
    inline static constexpr int lastCharacterButton = 60;
    inline static constexpr int finishButton = 61;
    inline static constexpr int backspaceButton = 62;
    inline static constexpr int firstXByte = 17;
    inline static constexpr int firstYScanline = 210;
    inline static constexpr int columnStepBytes = 4;
    inline static constexpr int rowStepScanlines = 20;
    inline static constexpr int characterWidthBytes = 2;
    inline static constexpr int characterHeightScanlines = 20;
    inline static constexpr int nameBufferXByte = 32;
    inline static constexpr int nameBufferYScanline = 144;
    inline static constexpr int nameBufferWidthBytes = 16;

    static constexpr Pc98EntryRect button(int buttonId) noexcept {
        if (buttonId >= firstCharacterButton &&
            buttonId <= lastCharacterButton) {
            const int zeroBased = buttonId - 1;
            const int column = zeroBased / 5;
            const int row = zeroBased % 5;
            return {firstXByte + column * columnStepBytes,
                    firstYScanline + row * rowStepScanlines,
                    characterWidthBytes, characterHeightScanlines};
        }
        if (buttonId == finishButton)
            return {17, 310, 6, 20};
        if (buttonId == backspaceButton)
            return {25, 310, 6, 20};
        return {-1, -1, 0, 0};
    }

    // BOTTAN_PIC uses JNBE (rather than JGE) for BTN_X11/X12.
    // At the first byte of columns 11 and 12 it searches the previous
    // column, whose BTN_LOC_CMP fails. Keep raster origin unchanged.
    static constexpr Pc98EntryRect hitButton(int buttonId) noexcept {
        auto rect = button(buttonId);
        if (buttonId >= 51 && buttonId <= 60) {
            ++rect.xBytes;
            --rect.widthBytes;
        }
        return rect;
    }

    static constexpr Pc98EntryRect nameBuffer() noexcept {
        return {nameBufferXByte, nameBufferYScanline,
                nameBufferWidthBytes, characterHeightScanlines};
    }
};

struct Pc98EntryAgeLayout {
    inline static constexpr int digitCount = 10;
    inline static constexpr int firstDigitXByte = 26;
    inline static constexpr int digitStepBytes = 3;
    inline static constexpr int digitYScanline = 238;
    inline static constexpr int digitWidthBytes = 3;
    inline static constexpr int digitHeightScanlines = 21;
    inline static constexpr int confirmSemanticId = digitCount;
    inline static constexpr int displayTensXByte = 38;
    inline static constexpr int displayOnesXByte = 40;
    inline static constexpr int displayYScanline = 144;
    inline static constexpr int displayCharacterWidthBytes = 2;
    inline static constexpr int displayCharacterHeightScanlines = 20;

    static constexpr Pc98EntryRect digit(int value) noexcept {
        if (value < 0 || value >= digitCount) return {-1, -1, 0, 0};
        return {firstDigitXByte + digitStepBytes * value,
                digitYScanline, digitWidthBytes, digitHeightScanlines};
    }
    static constexpr Pc98EntryRect displayTens() noexcept {
        return {displayTensXByte, displayYScanline,
                displayCharacterWidthBytes, displayCharacterHeightScanlines};
    }
    static constexpr Pc98EntryRect displayOnes() noexcept {
        return {displayOnesXByte, displayYScanline,
                displayCharacterWidthBytes, displayCharacterHeightScanlines};
    }
    static constexpr Pc98EntryRect confirm() noexcept {
        return {17, 310, 5, 21};
    }
};

struct Pc98EntryBirthdayLayout {
    inline static constexpr int monthCount = 12;
    inline static constexpr int monthColumns = 3;
    inline static constexpr int monthFirstXByte = 6;
    inline static constexpr int monthFirstYScanline = 42;
    inline static constexpr int monthColumnStepBytes = 25;
    inline static constexpr int monthRowStepScanlines = 86;
    inline static constexpr int monthWidthBytes = 21;
    inline static constexpr int monthHeightScanlines = 81;
    inline static constexpr int dayColumns = 7;
    inline static constexpr int dayRows = 6;
    inline static constexpr int dayColumnStepBytes = 3;
    inline static constexpr int dayRowStepScanlines = 13;
    inline static constexpr int dayCellWidthBytes = 3;
    inline static constexpr int dayCellHeightScanlines = 13;
    inline static constexpr int promptXByte = 26;
    inline static constexpr int promptYScanline = 15;
    inline static constexpr int dateYearXByte = 3;
    inline static constexpr int dateMonthXByte = 3 + 5;
    inline static constexpr int dateDayXByte = 3 + 5 + 3;
    inline static constexpr int dateScanline = 20;
    inline static constexpr int dateYearWidth = 4;
    inline static constexpr int dateMonthWidth = 2;
    inline static constexpr int dateDayWidth = 2;
    inline static constexpr int yearHeaderOffsetBytes = -4;
    inline static constexpr int yearHeaderOffsetScanlines = 0;
    inline static constexpr int monthHeaderOffsetBytes = -3;
    inline static constexpr int monthHeaderOffsetScanlines = 10;

    static constexpr Pc98EntryRect monthPanel(int monthOffset) noexcept {
        if (monthOffset < 0 || monthOffset >= monthCount)
            return {-1, -1, 0, 0};
        const int row = monthOffset / monthColumns;
        const int column = monthOffset % monthColumns;
        return {monthFirstXByte + column * monthColumnStepBytes,
                monthFirstYScanline + row * monthRowStepScanlines,
                monthWidthBytes, monthHeightScanlines};
    }

    static constexpr Pc98EntryRect dayCell(int monthOffset, int day,
                                            int firstWeekday,
                                            int daysInMonth) noexcept {
        if (monthOffset < 0 || monthOffset >= monthCount || day < 1 ||
            day > daysInMonth || firstWeekday < 0 ||
            firstWeekday >= dayColumns) {
            return {-1, -1, 0, 0};
        }
        const auto panel = monthPanel(monthOffset);
        const int index = firstWeekday + day - 1;
        const int row = index / dayColumns;
        if (row >= dayRows) return {-1, -1, 0, 0};
        const int column = index % dayColumns;
        return {panel.xBytes + column * dayColumnStepBytes,
                panel.yScanline + row * dayRowStepScanlines,
                dayCellWidthBytes, dayCellHeightScanlines};
    }
};

struct Pc98EntryBloodTypeLayout {
    inline static constexpr int choiceCount = 4;
    inline static constexpr std::array<int, choiceCount> leftBytes{
        26, 34, 43, 50};
    inline static constexpr std::array<int, choiceCount> widthsBytes{
        3, 3, 3, 5};
    inline static constexpr int yScanline = 238;
    inline static constexpr int heightScanlines = 17;

    static constexpr Pc98EntryRect choice(int index) noexcept {
        if (index < 0 || index >= choiceCount) return {-1, -1, 0, 0};
        const auto offset = static_cast<std::size_t>(index);
        return {leftBytes[offset], yScanline, widthsBytes[offset],
                heightScanlines};
    }
};

// PARAINIT.TXT's initial New/Restore SLCTX uses this exact SLCPOS(6) anchor.
inline constexpr Pc98Anchor kPc98InitialTitleSelector{32, 150,
                                                       Pc98CoordinateDomain::Selector};

// KOSO4/WIDDIRSL.ASM: WIDDIMX/Y, WIDMSIZX/Y and SLCTCHK.
// The pointer supplied by the host is already in the 640x480 logical canvas;
// its first 400 lines correspond to the source PC-98 graphics raster without
// a host offset (Pc98VideoPresenter::drawSourcePageAtOrigin).
// This hit rectangle is NOT the PT1 image's header (which starts lower).
struct Pc98MushaDirectionLayout {
    inline static constexpr std::array<int, 5> leftBytes{70,70,67,73,66};
    inline static constexpr std::array<int, 5> topScanlines{230,310,270,270,184};
    inline static constexpr int widthBytes = 4;
    inline static constexpr int heightScanlines = 32;

    // MSCMV2 applies ADJMOV before ADJUSR converts X to bytes.
    static constexpr int hitTestSourceCursor(int xPixel, int yScanline) noexcept {
        if (xPixel < 0 || yScanline < 0 || xPixel >= 640 || yScanline >= 400)
            return 0;
        return hitTestPixel(std::min(xPixel, 608), std::min(yScanline, 368));
    }

    // 0=no direction; 1=up,2=down,3=left,4=right,5=camp.
    static constexpr int hitTestPixel(int xPixel, int yScanline) noexcept {
        if (xPixel < 0 || yScanline < 0 || xPixel >= 640 || yScanline >= 400)
            return 0;
        const int xByte = xPixel / kPc98GraphBytePixelWidth;
        for (std::size_t i = 0; i < leftBytes.size(); ++i) {
            if (xByte >= leftBytes[i] && xByte < leftBytes[i] + widthBytes &&
                yScanline >= topScanlines[i] &&
                yScanline < topScanlines[i] + heightScanlines)
                return static_cast<int>(i + 1);
        }
        return 0;
    }
};

} // namespace pm2
