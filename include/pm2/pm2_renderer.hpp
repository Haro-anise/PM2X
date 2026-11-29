#pragma once

#include "pm2/framebuffer.hpp"
#include "pm2/host_screen_context.hpp"
#include "pm2/game_state_view.hpp"
#include "pm2/pc98_resource_catalog.hpp"
#include "pm2/display_palette.hpp"
#include "pm2/pc98_text.hpp"
#include "pm2/shell.hpp"
#include "pm2/pc98_host_layout.hpp"
#include "pm2/ui_layout_snapshot.hpp"
#include "pm2/presentation_input.hpp"

#include <string>

namespace pm2 {

class PM2Renderer {
public:
    explicit PM2Renderer(Pc98HostLayout layout = Pc98HostLayout::retail640x480(),
                         const Pc98GlyphAtlas* glyphs = nullptr,
                         const Pc98VisualCatalog* visuals = nullptr)
        : layout_(layout), glyphs_(glyphs), visuals_(visuals) {}

    bool render(const HostScreenContext& screen,
                SceneId retailScene,
                const PM2GameStateView* retailView,
                Image& frame,
                std::string& error,
                const Image* battleBackdrop = nullptr,
                const Pm2UiLayoutSnapshot* uiSnapshot = nullptr,
                PresentationInputViewport* inputViewport = nullptr,
                const Pc98PaletteTable* nameSetupPalette = nullptr) const;

    // Render the source-owned PC-98 640x400 indexed page.
    bool renderPc98SourcePage(const PM2GameStateView& retailView,
                              Image& page, std::string& error) const;

private:
    Pc98HostLayout layout_;
    const Pc98GlyphAtlas* glyphs_{};
    const Pc98VisualCatalog* visuals_{};
};

} // namespace pm2
