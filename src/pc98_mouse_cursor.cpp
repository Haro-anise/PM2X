#include "pm2/pc98_mouse_cursor.hpp"

#include "pm2/display_palette.hpp"

#include <algorithm>
#include <array>

namespace pm2 {

namespace {

#include "pc98_cursor_atlas.inc"

Pc98ItemIconImage decodeCursor(const std::array<std::uint8_t, 640>& block,
                               int height) {
    Pc98ItemIconImage image;
    image.width = 32;
    image.height = height;
    image.indexedPixels.resize(32U * height);
    image.alpha.resize(32U * height);
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < 32; ++x) {
            const auto byte = y * 4 + x / 8;
            const auto bit = 0x80 >> (x % 8);
            const auto pixel = y * 32 + x;
            std::uint8_t color = 0;
            for (int plane = 0; plane < 4; ++plane) {
                if (block[plane * 128 + byte] & bit)
                    color |= 1 << plane;
            }
            image.indexedPixels[pixel] = color;
            image.alpha[pixel] = block[512 + byte] & bit ? 0 : 255;
        }
    }
    return image;
}

} // namespace

Pc98MouseCursor::Pc98MouseCursor()
    : image_(decodeCursor(kPointer, 32)),
      textWaitOff_(decodeCursor(kWaitOff, 12)),
      textWaitOn_(decodeCursor(kWaitOn, 12)) {}

bool Pc98MouseCursor::hasTextWaitCursor() const noexcept {
    return textWaitOff_.width == 32 && textWaitOff_.height == 12 &&
           textWaitOff_.indexedPixels.size() == 32U * 12U &&
           textWaitOn_.width == 32 && textWaitOn_.height == 12 &&
           textWaitOn_.indexedPixels.size() == 32U * 12U;
}
bool Pc98MouseCursor::draw(Image& target, const Pc98PaletteTable& palette,
                           int hostX, int hostY, const PresentationInputViewport& viewport,
                           bool keepSpriteInsideSource) const {
    constexpr int kSourceCursorMaxX = 640 - 32;
    constexpr int kSourceCursorMaxY = 400 - 32;
    const auto [sourceX, sourceY] = viewport.toSource(hostX, hostY);
    if (!target.valid() || !palette.active || image_.width != 32 ||
        sourceX < 0 || sourceY < 0) return false;
    // VMUSCOR.ASM ADJMOV clamps CURNEWX/CURNEWY to 608,368 before saving or
    // putting the full 32x32 block. Keep the pointer hit coordinate separate:
    // only the sprite origin is clamped here.
    const int cursorX = keepSpriteInsideSource
        ? viewport.x + std::min(sourceX, kSourceCursorMaxX) : hostX;
    const int cursorY = keepSpriteInsideSource
        ? viewport.y + std::min(sourceY, kSourceCursorMaxY) : hostY;
    for (int y = 0; y < 32; ++y) for (int x = 0; x < 32; ++x) {
        const auto src = y * 32 + x;
        const int dx = cursorX + x, dy = cursorY + y;
        if (image_.alpha[src] == 0 || dx < viewport.x || dy < viewport.y ||
            dx >= viewport.x + viewport.width || dy >= viewport.y + viewport.height ||
            dx < 0 || dy < 0 || dx >= int(target.width) || dy >= int(target.height)) continue;
        const auto color = resolve_source_color(palette, image_.indexedPixels[src]);
        const auto dst = (static_cast<std::size_t>(dy) * target.width + dx) * 4;
        target.pixels[dst] = color.r;
        target.pixels[dst + 1] = color.g;
        target.pixels[dst + 2] = color.b;
        target.pixels[dst + 3] = 255;
    }
    return true;
}

bool Pc98MouseCursor::drawTextWait(
    Image& target, const Pc98PaletteTable& palette, int sourceXByte,
    int sourceY, bool onPhase,
    const PresentationInputViewport& viewport) const {
    if (!target.valid() || !palette.active || !hasTextWaitCursor() ||
        sourceXByte < 0 || sourceXByte >= 80 || sourceY < 0 || sourceY >= 400)
        return false;
    const auto& cursor = onPhase ? textWaitOn_ : textWaitOff_;
    bool drawn = false;
    for (int y = 0; y < cursor.height; ++y) {
        for (int x = 0; x < cursor.width; ++x) {
            const auto src = static_cast<std::size_t>(y * cursor.width + x);
            // VMUSCR2 VRAM_PUT writes four bytes and then adds stride-4.
            // Preserve the resulting linear row spill at the right edge.
            const auto byteOffset = static_cast<std::uint16_t>(
                (sourceY + y) * 80 + sourceXByte + x / 8);
            if (byteOffset >= 32000U) continue;
            const int dx = viewport.x + (byteOffset % 80) * 8 + x % 8;
            const int dy = viewport.y + byteOffset / 80;
            if (cursor.alpha[src] == 0 || dx < viewport.x || dy < viewport.y ||
                dx >= viewport.x + viewport.width ||
                dy >= viewport.y + viewport.height || dx < 0 || dy < 0 ||
                dx >= static_cast<int>(target.width) ||
                dy >= static_cast<int>(target.height))
                continue;
            const auto color = resolve_source_color(palette, cursor.indexedPixels[src]);
            const auto dst = (static_cast<std::size_t>(dy) * target.width +
                              static_cast<std::size_t>(dx)) * 4U;
            target.pixels[dst] = color.r;
            target.pixels[dst + 1U] = color.g;
            target.pixels[dst + 2U] = color.b;
            target.pixels[dst + 3U] = 255;
            drawn = true;
        }
    }
    return drawn;
}
} // namespace pm2
