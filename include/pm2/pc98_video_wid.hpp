#pragma once

#include "pm2/pc98_indexed_surface.hpp"
#include "pm2/pc98_resource_catalog.hpp"
#include "pm2/pc98_script_session.hpp"
#include "pm2/pc98_video_commands.hpp"
#include "pm2/pc98_vtx_writer.hpp"
#include "pm2/pc98_text.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace pm2 {

struct Pc98TextWindowRect {
    int xBytes{};
    int y{};
    int widthBytes{};
    int height{};
};

struct Pc98VideoFrameAssets {
    std::array<const Pc98ItemIconImage*, 4> selectorCorners{};
    std::array<const Pc98ItemIconImage*, 4> thinCorners{};
    std::array<const Pc98ItemIconImage*, 4> multiCorners{};
    const Pc98ItemIconImage* specialFrame{};
};

class Pc98VideoWid {
public:
    static std::size_t drawSelectorFrame(
        RetailBackgroundState& target, Pc98TextWindowRect rect,
        const std::array<const Pc98ItemIconImage*, 4>& corners = {});
    static std::size_t updateSelectorSelection(
        Pc98VideoState& video, std::optional<Pc98ByteRect> previous,
        std::optional<Pc98ByteRect> next, bool bothPages,
        std::vector<HardwarePage>* writeTrace = nullptr);
    static std::size_t drawGawaFrame(
        RetailBackgroundState& target, Pc98TextWindowRect rect,
        bool fifthBand = false,
        const Pc98VideoFrameAssets& assets = {},
        bool drawMultiCorners = false,
        std::array<std::uint8_t, 4> bands = {0, 15, 8, 7});
    // WIDMULT BRINK_ON/OFF: WID_GAWA_2T/1T without JI_TEXT or WIDSHOW.
    static std::size_t drawWIDMULTFocusFrame(
        RetailBackgroundState& target, Pc98TextWindowRect rect, bool focused,
        const Pc98VideoFrameAssets& assets = {});
    // KOSO4/WIDDISK + KOSO3/DSKWID disk-read error window. This is a
    // transient source overlay, separate from the WIDDATSL save/load modal.
    static std::size_t drawDiskErrorWindow(
        RetailBackgroundState& target, std::string_view filename,
        const Pc98GlyphAtlas* atlas, std::string& diagnostic);
    static std::size_t drawSpecialTextFrame(
        RetailBackgroundState& target, int xBytes, int y,
        const Pc98VideoFrameAssets& assets, std::string& diagnostic);
    static std::size_t drawFace(RetailBackgroundState& target,
                                const RetailFaceState& face);
    static std::size_t clearText(RetailBackgroundState& target,
                                 Pc98ByteRect rect, int backgroundStyle);
    static std::size_t invertSelectorRow(RetailBackgroundState& target,
                                         Pc98ByteRect rect,
                                         std::uint8_t planeMask = 0x0fU);
    static Pc98VtxRasterResult rasterizeDirectVtxText(
        RetailBackgroundState& target, const Pc98GlyphAtlas* atlas,
        std::string_view text, int xBytes, int y, int sizeMode,
        std::uint8_t colorIndex, int mode);
    static Pc98VtxRasterResult rasterizeVtxText(
        RetailBackgroundState& target, const Pc98GlyphAtlas* atlas,
        std::string_view shiftJis, Pc98ByteRect clip,
        int cursorXBytes, int cursorY, int sizeMode,
        std::uint8_t colorIndex, int lineStepScanlines,
        int backgroundStyle = 1, bool outlined = false,
        bool thickenSmall = false,
        // TALKER window text wraps/scrolls; direct VTXPRA/POR only clips.
        bool wrapAndScroll = true);
    // TALKER fragments share a source line origin and do not imply TKTLF.
    static Pc98VtxRasterResult rasterizeVtxText(
        RetailBackgroundState& target, const Pc98GlyphAtlas* atlas,
        std::string_view shiftJis, Pc98ByteRect clip,
        int cursorXBytes, int cursorY, int sizeMode,
        std::uint8_t colorIndex, int lineStepScanlines,
        int backgroundStyle, bool outlined, bool thickenSmall,
        bool wrapAndScroll, int lineOriginXBytes, bool advanceLine,
        int maxByteColumns = 0, int maxLines = 0);
    static std::size_t restoreCapturedRecords(
        RetailBackgroundState& target,
        std::span<const CapturedVram> records);
};

} // namespace pm2
