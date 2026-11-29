#include "pm2/display_palette.hpp"

#include <cstddef>

namespace pm2 {

Pc98PaletteTable resolve_source_palette(const RetailPaletteState& state,
                                        int target) noexcept {
    if (target < 0 || target >= static_cast<int>(state.tables.size())) {
        return {};
    }
    if (state.committedDisplay.active)
        return resolve_source_palette(state.committedDisplay);
    return resolve_source_palette(
        state.tables[static_cast<std::size_t>(target)]);
}

Pc98PaletteTable resolve_source_palette(
    const Pc98PaletteTable& source) noexcept {
    return source.active ? source : Pc98PaletteTable{};
}

Pc98PaletteTable resolve_pc98_display_palette(const RetailPaletteState& state,
                                              int displayMode) {
    auto palette = resolve_source_palette(state, state.selectedTarget);
    applyPc98PaletteOutputMode(palette, displayMode);
    return palette;
}

Pc98Rgb resolve_source_color(const Pc98PaletteTable& source,
                             std::uint8_t index) {
    const auto colorIndex = static_cast<std::size_t>(index & 0x0fU);
    if (source.committedModes[colorIndex] == Pc98HardwareMode::Bw) {
        const auto gray = pc98LcdRankToHostRgb8(source.lcdRanks[colorIndex]);
        return {gray.red, gray.green, gray.blue};
    }
    return source.colors[colorIndex];
}

bool colorize_indexed_surface(const IndexedSurface& surface,
                              const Pc98PaletteTable& source,
                              Image& image,
                              std::string& error) {
    error.clear();
    image = {};
    if (surface.width == 0 || surface.height == 0 || !source.active) {
        error = "indexed surface requires dimensions and a resolved source palette";
        return false;
    }
    const auto count = static_cast<std::size_t>(surface.width) * surface.height;
    if (surface.indices.size() != count || surface.coverage.size() != count) {
        error = "indexed surface indices or coverage do not match its dimensions";
        return false;
    }
    image.width = surface.width;
    image.height = surface.height;
    image.pixels.assign(count * 4U, 0U);
    for (std::size_t i = 0; i < count; ++i) {
        const auto alpha = surface.coverage[i];
        if (alpha == 0U) continue;
        const auto color = resolve_source_color(source, surface.indices[i]);
        const auto offset = i * 4U;
        image.pixels[offset] = color.r;
        image.pixels[offset + 1U] = color.g;
        image.pixels[offset + 2U] = color.b;
        image.pixels[offset + 3U] = alpha;
    }
    return true;
}

} // namespace pm2
