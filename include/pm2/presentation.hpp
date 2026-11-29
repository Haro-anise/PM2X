#pragma once

#include "pm2/framebuffer.hpp"
#include "pm2/game_state_view.hpp"
#include "pm2/host_screen_context.hpp"
#include "pm2/pc98_text.hpp"
#include "pm2/display_palette.hpp"
#include "pm2/shell.hpp"

#include <cstdint>
#include <string>

namespace pm2 {

class ResourceProvider;

// Host-only presentation cache. Retail state remains authoritative; this cache
// retains only the already-composed framebuffer needed to freeze the exact
// base presentation while a global modal owns the top-level screen.
class HostFrameCache {
public:
    void capture(const HostScreenContext& context, SceneId scene,
                 const Image& frame);
    [[nodiscard]] const Image* frozenBase(
        const HostScreenContext& context) const noexcept;
    // Retains only the last PC-98-composed field frame for use as the source
    // battle's underlay. It is not an owner and cannot promote field content.
    void captureBattleBackdrop(const HostScreenContext& context,
                               const Image& frame);
    [[nodiscard]] const Image* battleBackdrop(
        const HostScreenContext& context) const noexcept;
    void invalidate() noexcept;

    [[nodiscard]] bool valid() const noexcept { return valid_; }
    [[nodiscard]] SceneId scene() const noexcept { return scene_; }
    [[nodiscard]] std::uint64_t generation() const noexcept { return generation_; }

private:
    Image frame_;
    Image battleBackdrop_;
    HostScreenOwner baseOwner_{HostScreenOwner::Shell};
    SceneId scene_{SceneId::Shell};
    std::uint64_t generation_{};
    std::uint64_t battleBackdropGeneration_{};
    bool valid_{};
    bool battleBackdropValid_{};
};

// PC-98 title art decoded from the original retail PT1 resources.
struct Pc98TitleArt {
    Image background; // composed OPN07L/OPN07R + OPN08 on the 640x400 PC-98 plane
    IndexedSurface sourceSurface;
    Pc98PaletteTable sourcePalette; // OPNPALET record 6 for the final title plate
    Pc98PaletteTable selectorPalette; // OPNPALET record 0 selected by START.TXT

    [[nodiscard]] bool valid() const noexcept;
};

bool load_pc98_title_art(const ResourceProvider& resources,
                         Pc98TitleArt& art,
                         std::string& error);

bool compose_title_screen(const Pc98TitleArt* titleArt,
                          Image& frame,
                          std::string& error);
bool compose_save_load_modal(const Image& frozenBase,
                             const PM2GameStateView& view,
                             int selected,
                             const Pc98GlyphAtlas* glyphs,
                             Image& frame,
                             std::string& error,
                             const Pc98VisualCatalog* visuals = nullptr);

} // namespace pm2
