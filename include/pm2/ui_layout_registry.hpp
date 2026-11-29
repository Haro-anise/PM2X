#pragma once

#include "pm2/game_state_view.hpp"
#include "pm2/host_screen_context.hpp"
#include "pm2/ui_layout_snapshot.hpp"

#include <string>
#include <vector>

namespace pm2 {

// WIDSLCT's raw-byte source option width (with its eight-byte minimum), row
// clip and hit rows are shared by rendering and input. FontManager metrics
// never change this geometry.
struct Pm2SourceSelectorLayout {
    Pc98Anchor origin{};
    Pm2FocusRect textBounds{};
    int optionWidthPixels{};
    std::vector<Pm2FocusRect> optionBounds;
};

[[nodiscard]] bool build_source_selector_layout(
    const PM2GameStateView& view, Pm2SourceSelectorLayout& layout,
    std::string& error);

// Build source-backed visual layers and focus geometry for the layout domains
// already recovered in QVIDEO and the PC-98 WID tables. This is read-only; it
// does not submit input or mutate RetailSession.
[[nodiscard]] Pm2UiLayoutDetails build_ui_layout_details(
    const PM2GameStateView& view, const HostScreenContext& hostState);

} // namespace pm2
