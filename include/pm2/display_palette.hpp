#pragma once

#include "pm2/framebuffer.hpp"
#include "pm2/pc98_resource_catalog.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace pm2 {

struct IndexedSurface {
    std::uint32_t width{};
    std::uint32_t height{};
    std::vector<std::uint8_t> indices;
    // Source coverage is kept byte-for-byte. Zero is transparent; nonzero
    // values retain their mask coverage in the colorized surface.
    std::vector<std::uint8_t> coverage;
};

Pc98PaletteTable resolve_source_palette(const RetailPaletteState& state,
                                        int target) noexcept;
Pc98PaletteTable resolve_source_palette(
    const Pc98PaletteTable& source) noexcept;
Pc98PaletteTable resolve_pc98_display_palette(const RetailPaletteState& state,
                                              int displayMode);
Pc98Rgb resolve_source_color(const Pc98PaletteTable& source,
                             std::uint8_t index);

bool colorize_indexed_surface(const IndexedSurface& surface,
                              const Pc98PaletteTable& source,
                              Image& image,
                              std::string& error);

} // namespace pm2
