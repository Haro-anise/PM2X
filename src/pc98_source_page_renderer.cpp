#include "pm2/pc98_source_page_renderer.hpp"

#include "pm2/display_palette.hpp"
#include "pm2/pm2_renderer.hpp"
#include "pm2/pc98_video_presenter.hpp"

namespace pm2 {

bool PM2Renderer::renderPc98SourcePage(const PM2GameStateView& retailView,
                                       Image& page,
                                       std::string& error) const {
    return render_pc98_source_page(retailView.background,
                                   retailView.palette, page, error);
}

bool render_pc98_source_page(const RetailBackgroundState& page,
                             const RetailPaletteState& palettes,
                             Image& output, std::string& error) {
    const auto palette = resolve_source_palette(
        palettes, palettes.selectedTarget);
    return Pc98VideoPresenter::renderSourcePage(page, palette, output, error);
}

} // namespace pm2
