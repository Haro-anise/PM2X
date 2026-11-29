#pragma once

#include "pm2/pc98_script_session.hpp"
#include "pm2/pc98_video_wid.hpp"
#include "pm2/pc98_video_state.hpp"

#include <cstddef>
#include <array>
#include <string>
#include <string_view>

namespace pm2 {

class Pc98VideoGraph {
public:
    // KOSO4/WIDGRAP.ASM WID_PR_FRAME -> WID_FLAME_GRAPH, followed by
    // WIDONEGRP label/value/bar underlays; caller snapshots BACK_SAVE first.
    static std::size_t rasterizeGenericFrame(
        RetailBackgroundState& target, int xBytes, int y, int count, const Pc98VisualCatalog* visuals,
        std::string_view sourceScript, std::size_t sourceLine);
    static std::size_t rasterizeGenericRowBackground(
        RetailBackgroundState& target, int windowType, int xBytes, int y,
        int row);
    static std::size_t rasterizeRecordBar(
        RetailBackgroundState& target, int kind, int xBytes, int y,
        int row, int value, std::string_view sourceScript,
        std::size_t sourceLine);
    static std::size_t rasterizeGenericRecordLamp(
        RetailBackgroundState& target, int xBytes, int y, int row,
        int color, std::string_view sourceScript,
        std::size_t sourceLine);
    static Pc98VtxRasterResult rasterizeName(
        RetailBackgroundState& target, const Pc98GlyphAtlas* atlas,
        std::string_view text, int xBytes, int y, int color, int sizeMode,
        std::string_view sourceScript, std::size_t sourceLine);
    static std::size_t rasterizeIcon(
        RetailBackgroundState& target, const Pc98ItemIconImage& icon,
        int xBytes, int y, std::string_view sourceScript,
        std::size_t sourceLine);
    static std::size_t rasterizeTournament(
        RetailBackgroundState& target, const RetailTournamentState& tournament,
        const std::array<std::array<std::uint8_t, 16>, 4>& attributes,
        const Pc98GlyphAtlas* atlas, const Pc98VisualCatalog* visuals,
        std::string_view sourceScript, std::size_t sourceLine,
        std::string& diagnostic);
    static std::size_t rasterizeTournamentEntryName(
        RetailBackgroundState& target, const RetailTournamentState& tournament,
        int entryNumber, const Pc98GlyphAtlas* atlas,
        const Pc98VisualCatalog* visuals, std::string_view sourceScript,
        std::size_t sourceLine, std::string& diagnostic);
    static std::size_t rasterizeTournamentDecorations(
        RetailBackgroundState& target, std::string_view sourceScript,
        std::size_t sourceLine);
    static std::size_t rasterizeTournamentShockPhase(
        RetailBackgroundState& target, int leftSlot, int rightSlot,
        std::string_view sourceScript, std::size_t sourceLine);
};

} // namespace pm2
