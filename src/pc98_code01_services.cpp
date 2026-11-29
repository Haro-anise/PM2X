#include "pm2/pc98_code01_services.hpp"

#include <algorithm>
#include <array>
#include <cstdlib>
#include <filesystem>
#include <stdexcept>
#include <string>

namespace pm2 {
namespace {

constexpr int kScreenWidth = 640;
constexpr int kScreenHeight = 400;
struct VtxCallFrame {
    std::uint16_t xByteColumn;
    std::uint16_t y;
    std::array<char, 64> text{};
};

bool shiftJisLeadByte(std::uint8_t byte) noexcept {
    return (byte >= 0x81U && byte <= 0x9fU) ||
           (byte >= 0xe0U && byte <= 0xfcU);
}

std::int32_t paintVtxGlyph(
    std::string_view text, int xByteColumns, int y,
    std::vector<std::uint8_t>& pixels,
    std::vector<std::uint8_t>& alpha,
    const Pc98GlyphAtlas* hostAtlas, int sizeMode,
    std::uint8_t colorIndex, Pc98VtxWriteMode mode) {
    if (pixels.size() != static_cast<std::size_t>(kScreenWidth * kScreenHeight) ||
        alpha.size() != static_cast<std::size_t>(kScreenWidth * kScreenHeight)) {
        throw std::runtime_error("VTXPFC visible VRAM is not 640x400");
    }

    std::string error;
    if (hostAtlas == nullptr)
        throw std::logic_error("VTX atlas was not initialized by its caller");

    std::vector<Pc98TextToken> tokens;
    if (!decodePc98VtxText(text, tokens, error))
        throw std::runtime_error("VTX Shift-JIS: " + error);
    if (tokens.empty()) return 0;

    const auto& token = tokens.front();
    if (token.lineBreak) return 0;
    const auto glyphIt = hostAtlas->glyphs.find(token.glyph);
    if (glyphIt == hostAtlas->glyphs.end())
        throw std::runtime_error("VTX missing PC-98 glyph");

    const auto& glyph = glyphIt->second;
    if (glyph.width <= 0 || glyph.height <= 0 ||
        glyph.coverage.size() != static_cast<std::size_t>(glyph.width) *
                                     static_cast<std::size_t>(glyph.height)) {
        throw std::runtime_error("VTX malformed PC-98 glyph bitmap");
    }
    const Pc98ByteRect clip{Pc98ByteX{0U}, 0U, 80U, 400U};
    const Pc98VtxLayout layout{clip, xByteColumns, y, 16, 1, false,
                               xByteColumns, false};
    const Pc98VtxWriteStyle style{
        sizeMode, colorIndex, mode,
        mode != Pc98VtxWriteMode::Fuchi && sizeMode == 0};
    const auto raster = Pc98VtxWriter::rasterizeVisible(
        pixels, alpha, kScreenWidth, kScreenHeight, *hostAtlas, text,
        style, layout);
    if (!raster.success)
        throw std::runtime_error("VTX raster: " + raster.diagnostic);

    const auto outputWidth = sizeMode == 1 ? glyph.width * 2 : glyph.width;
    const auto outputHeight = sizeMode == 0 ? glyph.height
        : sizeMode == 1 || sizeMode == 3 ? glyph.height * 2
        : glyph.height + glyph.height / 2;
    std::int32_t inkPixels = 0;
    for (int dy = 0; dy < outputHeight; ++dy) {
        const int sourceY = sizeMode == 1 || sizeMode == 3 ? dy / 2
            : sizeMode == 2 ? (dy / 3) * 2 + (dy % 3 == 2 ? 1 : 0) : dy;
        if (sourceY < 0 || sourceY >= glyph.height ||
            y + dy < 0 || y + dy >= kScreenHeight) continue;
        for (int dx = 0; dx < outputWidth; ++dx) {
            const int sourceX = sizeMode == 1 ? dx / 2 : dx;
            const int pixelX = xByteColumns * 8 + dx;
            if (sourceX < 0 || sourceX >= glyph.width ||
                pixelX < 0 || pixelX >= kScreenWidth) continue;
            if (glyph.coverage[static_cast<std::size_t>(sourceY * glyph.width +
                                                        sourceX)] != 0U)
                ++inkPixels;
        }
    }
    return inkPixels;
}

} // namespace

Pc98Code01VtxpfcResult dispatchPc98VtxText(
    std::string_view shiftJis, int startXByteColumns, int startY,
    int lineHeight, int sizeMode, std::uint8_t colorIndex,
    Pc98VtxWriteMode mode,
    std::vector<std::uint8_t>& indexedPixels,
    std::vector<std::uint8_t>& alpha,
    const Pc98GlyphAtlas* hostAtlas) {
    if (startXByteColumns < 0 || startXByteColumns >= 80 ||
        startY < 0 || startY >= kScreenHeight || lineHeight < 1 ||
        lineHeight > 64) {
        throw std::runtime_error("VTX cursor or line height outside PC-98 geometry");
    }
    if (sizeMode < 0 || sizeMode > 3 || colorIndex > 15U)
        throw std::runtime_error("VTX size or color outside PC-98 source range");
    if (mode != Pc98VtxWriteMode::Pset && mode != Pc98VtxWriteMode::Or &&
        mode != Pc98VtxWriteMode::Fuchi)
        throw std::runtime_error("VTX write mode is outside the source contract");
    if (indexedPixels.size() != static_cast<std::size_t>(kScreenWidth * kScreenHeight) ||
        alpha.size() != static_cast<std::size_t>(kScreenWidth * kScreenHeight)) {
        throw std::runtime_error("VTX visible VRAM is not 640x400");
    }

    Pc98GlyphAtlas fallbackAtlas;
    if (hostAtlas == nullptr) {
        std::filesystem::path font = "resources/pc98/FONT.BMP";
        if (const char* env = std::getenv("PM2X_PC98_FONT"); env && *env)
            font = env;
        std::string error;
        if (!loadPc98JpnFontBmpFile(font.string(), fallbackAtlas, error))
            throw std::runtime_error("VTX font: " + error);
        hostAtlas = &fallbackAtlas;
    }

    Pc98Code01VtxpfcResult result;
    int cursorX = startXByteColumns;
    int cursorY = startY;
    const auto startByteColumn = startXByteColumns;

    const auto drawGlyph = [&](std::string_view glyph, int glyphX, int glyphY) {
        // CODE01 operations 44–46 take WORD coordinates and an operation-1
        // string. DS:SI points into the parent's frame and nothing is copied
        // back to the child. Only the WORD coordinates and text reach VTX.
        VtxCallFrame frame{static_cast<std::uint16_t>(glyphX),
                           static_cast<std::uint16_t>(glyphY)};
        std::ranges::copy(glyph, frame.text.begin());
        const auto terminator = std::ranges::find(frame.text, '\0');
        const std::string_view callbackGlyph(
            frame.text.data(), static_cast<std::size_t>(terminator - frame.text.begin()));
        result.inkPixels += paintVtxGlyph(
            callbackGlyph, frame.xByteColumn, frame.y, indexedPixels, alpha,
            hostAtlas, sizeMode, colorIndex, mode);
        ++result.callbackCount;
    };

    for (std::size_t offset = 0; offset < shiftJis.size();) {
        const auto byte = static_cast<std::uint8_t>(shiftJis[offset]);
        if (byte == 0U) break;
        if (byte == 0x0dU) {
            cursorX = startByteColumn;
            cursorY += lineHeight;
            offset += std::min<std::size_t>(2U, shiftJis.size() - offset);
            continue;
        }
        if (byte == 0x09U) {
            ++offset;
            continue;
        }

        if (byte == static_cast<std::uint8_t>('@')) {
            drawGlyph(shiftJis.substr(offset, 1U), cursorX, cursorY);
            ++cursorX;
            ++offset;
            continue;
        }

        const auto count = shiftJisLeadByte(byte) ? 2U : 1U;
        if (count == 2U && offset + 1U >= shiftJis.size()) break;
        drawGlyph(shiftJis.substr(offset, count), cursorX, cursorY);
        cursorX += static_cast<int>(count);
        offset += count;
    }
    return result;
}

Pc98Code01VtxpfcResult dispatchPc98VtxpfcText(
    std::string_view shiftJis, int startXByteColumns, int startY,
    int lineHeight,
    std::vector<std::uint8_t>& indexedPixels,
    std::vector<std::uint8_t>& alpha,
    const Pc98GlyphAtlas* hostAtlas) {
    return dispatchPc98VtxText(shiftJis, startXByteColumns, startY,
        lineHeight, 0, 15U, Pc98VtxWriteMode::Fuchi,
        indexedPixels, alpha, hostAtlas);
}

} // namespace pm2
