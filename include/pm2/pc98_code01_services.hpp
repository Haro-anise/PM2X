#pragma once

#include "pm2/pc98_text.hpp"
#include "pm2/pc98_vtx_writer.hpp"

#include <cstddef>
#include <cstdint>
#include <string_view>
#include <vector>

namespace pm2 {

struct Pc98Code01VtxpfcResult {
    std::int32_t inkPixels{};
    std::size_t callbackCount{};
};

// Run PRNTEXT's source byte/glyph loop through the selected VTXPRN/VTXPOR/
// VTXPFC parent callback and the shared indexed raster writer.
[[nodiscard]] Pc98Code01VtxpfcResult dispatchPc98VtxText(
    std::string_view shiftJis, int startXByteColumns, int startY,
    int lineHeight, int sizeMode, std::uint8_t colorIndex,
    Pc98VtxWriteMode mode,
    std::vector<std::uint8_t>& indexedPixels,
    std::vector<std::uint8_t>& alpha,
    const Pc98GlyphAtlas* hostAtlas);

// VTXPFC defaults used by the source opening text.
[[nodiscard]] Pc98Code01VtxpfcResult dispatchPc98VtxpfcText(
    std::string_view shiftJis, int startXByteColumns, int startY,
    int lineHeight,
    std::vector<std::uint8_t>& indexedPixels,
    std::vector<std::uint8_t>& alpha,
    const Pc98GlyphAtlas* hostAtlas);

} // namespace pm2
