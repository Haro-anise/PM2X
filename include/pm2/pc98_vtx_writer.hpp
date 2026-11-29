#pragma once

#include "pm2/pc98_indexed_surface.hpp"
#include "pm2/pc98_text.hpp"

#include <cstdint>
#include <span>
#include <string>
#include <string_view>

namespace pm2 {

struct RetailBackgroundState;

enum class Pc98VtxWriteMode : std::uint8_t { Pset, Or, Fuchi };

struct Pc98VtxWriteStyle {
    int sizeMode{};
    std::uint8_t colorIndex{};
    Pc98VtxWriteMode mode{Pc98VtxWriteMode::Or};
    bool thickenSmall{};
};

struct Pc98VtxLayout {
    Pc98ByteRect clip{};
    int cursorXBytes{};
    int cursorY{};
    int lineStepScanlines{16};
    int backgroundStyle{1};
    bool wrapAndScroll{};
    int lineOriginXBytes{};
    bool advanceLine{};
    // TALKER.ASM::TK2WDCHR applies a window-specific punctuation rewrite
    // and hanging punctuation rule. Direct PICTUER VTX keeps original bytes.
    bool applyTalkerPunctuation{};
    int maxByteColumns{};
    int maxLines{};
};

struct Pc98VtxRasterResult {
    bool success{};
    int cursorXBytes{};
    int cursorY{};
    int glyphsDrawn{};
    int scrolledRows{};
    std::string diagnostic;
};

class Pc98VtxWriter {
public:
    static Pc98VtxRasterResult rasterizeVisible(
        RetailBackgroundState& target, const Pc98GlyphAtlas& atlas,
        std::string_view text, const Pc98VtxWriteStyle& style,
        const Pc98VtxLayout& layout);
    static Pc98VtxRasterResult rasterizeVisible(
        Pc98IndexedSurface& target, const Pc98GlyphAtlas& atlas,
        std::string_view text, const Pc98VtxWriteStyle& style,
        const Pc98VtxLayout& layout);
    static Pc98VtxRasterResult rasterizeVisible(
        std::span<std::uint8_t> indexedPixels,
        std::span<std::uint8_t> alpha, int width, int height,
        const Pc98GlyphAtlas& atlas, std::string_view text,
        const Pc98VtxWriteStyle& style, const Pc98VtxLayout& layout);
    static Pc98VtxRasterResult rasterizeMonochromeLine(
        VideoRamView destination, int widthPixels, int height,
        const Pc98GlyphAtlas& atlas, std::string_view line,
        int startXBytes, int startY, const Pc98VtxWriteStyle& style,
        bool allowTrailingEditorByte, int lineStepScanlines = 16,
        bool initializeWhiteBackground = false);
};

} // namespace pm2
