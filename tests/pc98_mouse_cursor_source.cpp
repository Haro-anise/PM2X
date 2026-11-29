#include "pm2/pc98_mouse_cursor.hpp"
#include "pm2/display_palette.hpp"
#include "pm2/sha256.hpp"

#include <cstdint>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

void require(bool condition, const std::string& message) {
    if (!condition) throw std::runtime_error(message);
}

constexpr pm2::Pc98Rgb kBackground{3, 5, 7};

pm2::Image makeFrame() {
    pm2::Image frame;
    frame.width = 660;
    frame.height = 520;
    frame.pixels.resize(static_cast<std::size_t>(frame.width) * frame.height * 4U);
    for (std::size_t offset = 0; offset < frame.pixels.size(); offset += 4U) {
        frame.pixels[offset] = kBackground.r;
        frame.pixels[offset + 1U] = kBackground.g;
        frame.pixels[offset + 2U] = kBackground.b;
        frame.pixels[offset + 3U] = 255;
    }
    return frame;
}

pm2::Pc98PaletteTable makePalette() {
    pm2::Pc98PaletteTable palette;
    palette.active = true;
    for (std::size_t i = 0; i < palette.colors.size(); ++i) {
        palette.colors[i] = {
            static_cast<std::uint8_t>(20U + i * 7U),
            static_cast<std::uint8_t>(80U + i * 5U),
            static_cast<std::uint8_t>(170U - i * 4U)};
    }
    return palette;
}

void requireExactOverlay(const pm2::Image& frame,
                         const pm2::Pc98ItemIconImage& cursor,
                         const pm2::Pc98PaletteTable& palette,
                         int left, int top) {
    bool sawOpaquePixel = false;
    bool sawTransparentPixel = false;
    for (int y = 0; y < static_cast<int>(frame.height); ++y) {
        for (int x = 0; x < static_cast<int>(frame.width); ++x) {
            const int cx = x - left;
            const int cy = y - top;
            const bool within = cx >= 0 && cx < 32 && cy >= 0 && cy < 32;
            const auto cursorIndex = within
                ? static_cast<std::size_t>(cy * 32 + cx)
                : std::size_t{0};
            const bool opaque = within && cursor.alpha[cursorIndex] != 0;
            const auto pixel = (static_cast<std::size_t>(y) * frame.width +
                                static_cast<std::size_t>(x)) * 4U;
            const auto expected = opaque
                ? palette.colors[cursor.indexedPixels[cursorIndex]]
                : kBackground;
            require(frame.pixels[pixel] == expected.r &&
                    frame.pixels[pixel + 1U] == expected.g &&
                    frame.pixels[pixel + 2U] == expected.b &&
                    frame.pixels[pixel + 3U] == 255,
                    "host cursor frame differs from the retail 32x32 source mask");
            sawOpaquePixel = sawOpaquePixel || opaque;
            sawTransparentPixel = sawTransparentPixel || (within && !opaque);
        }
    }
    require(sawOpaquePixel, "retail cursor fixture has no opaque pixels");
    require(sawTransparentPixel, "retail cursor mask lost its transparent pixels");
}

void requireExactWaitOverlay(const pm2::Image& frame,
                             const pm2::Pc98ItemIconImage& cursor,
                             const pm2::Pc98PaletteTable& palette,
                             int left, int top) {
    for (int y = 0; y < static_cast<int>(frame.height); ++y) {
        for (int x = 0; x < static_cast<int>(frame.width); ++x) {
            const int cx = x - left;
            const int cy = y - top;
            const bool within = cx >= 0 && cx < 32 && cy >= 0 && cy < 12;
            const auto cursorIndex = within
                ? static_cast<std::size_t>(cy * 32 + cx)
                : std::size_t{0};
            const bool opaque = within && cursor.alpha[cursorIndex] != 0;
            const auto pixel = (static_cast<std::size_t>(y) * frame.width +
                                static_cast<std::size_t>(x)) * 4U;
            const auto expected = opaque
                ? palette.colors[cursor.indexedPixels[cursorIndex]]
                : kBackground;
            require(frame.pixels[pixel] == expected.r &&
                    frame.pixels[pixel + 1U] == expected.g &&
                    frame.pixels[pixel + 2U] == expected.b &&
                    frame.pixels[pixel + 3U] == 255,
                    "text wait cursor differs from the retail 32x12 plane mask");
        }
    }
}

void requireRetailRaster(const pm2::Pc98ItemIconImage& image,
                         std::string_view indices, std::string_view alpha) {
    require(pm2::sha256(image.indexedPixels) == indices,
            "cursor indices differ from the retail bitmap");
    require(pm2::sha256(image.alpha) == alpha,
            "cursor alpha differs from the retail bitmap");
}

void testRetailCursorClampsSpriteOriginAndPreservesMask() {
    pm2::Pc98MouseCursor cursor;
    require(cursor.image().width == 32 && cursor.image().height == 32,
            "retail cursor block is not 32x32");
    require(cursor.hasTextWaitCursor(),
            "retail MSWWAT off/on cursor blocks were not recovered");
    const auto& waitOff = cursor.textWaitImage(false);
    const auto& waitOn = cursor.textWaitImage(true);
    require(waitOff.width == 32 && waitOff.height == 12 &&
                waitOn.width == 32 && waitOn.height == 12,
            "retail MSWWAT cursor is not 32x12");
    require(waitOff.indexedPixels != waitOn.indexedPixels,
            "retail MSWWAT off/on cursor phases collapsed to the same bitmap");

    requireRetailRaster(cursor.image(),
        "9d7a958babb4532eeadc93047ee7c46e42b4248ff350d04463d6b3f04d6ce9b2",
        "27eb807797d04801a358aa04000f60caa98151fece504139cb4d078eae0e2425");
    requireRetailRaster(waitOff,
        "8fd4daac01abb07660751b53ecca348c46b56c9c5a8742a9b02adaebe11774c8",
        "d984576bd161abdf1b7fa8bc6412c4c08accd1278c268cd4a40fd3ea2cb5d7a0");
    requireRetailRaster(waitOn,
        "56c5810a39d6e7f31572b7bc8955f1aa2d4496482bb6885ed52761939f2edf6f",
        "d984576bd161abdf1b7fa8bc6412c4c08accd1278c268cd4a40fd3ea2cb5d7a0");

    const auto palette = makePalette();
    constexpr pm2::PresentationInputViewport viewport{10, 20, 640, 480};
    auto frame = makeFrame();
    require(cursor.draw(frame, palette, 649, 419, viewport),
            "cursor at the lower-right source boundary was not drawn");
    // ADJMOV clamps the 32x32 sprite origin to (608,368), while keeping the
    // full block inside the 640x400 PC-98 source surface.
    requireExactOverlay(frame, cursor.image(), palette,
                        viewport.x + 608, viewport.y + 368);

    auto desktopEdge = makeFrame();
    require(cursor.draw(desktopEdge, palette, viewport.x + 608,
                        viewport.y + 375, viewport, false),
            "desktop pointer was not drawn at its click coordinate");
    // Use the taller test viewport so the old source clamp and the new
    // desktop hotspot can be compared with the entire sprite visible.
    requireExactOverlay(desktopEdge, cursor.image(), palette,
                        viewport.x + 608, viewport.y + 375);

    auto moved = makeFrame();
    require(cursor.draw(moved, palette, viewport.x + 123, viewport.y + 210,
                       viewport),
            "cursor within the source viewport was not drawn");
    requireExactOverlay(moved, cursor.image(), palette,
                        viewport.x + 123, viewport.y + 210);

    auto outside = makeFrame();
    const auto before = outside.pixels;
    require(!cursor.draw(outside, palette, viewport.x - 1, viewport.y,
                        viewport),
            "cursor outside the compositor viewport was drawn");
    require(outside.pixels == before,
            "out-of-viewport cursor changed the rendered frame");

    // VRAM_PUT shifts the 5-byte planar sprite/mask according to x&7.
    // The host renderer works per pixel, so every byte alignment must retain
    // the same retail bitmap and transparent mask.
    for (int offset = 0; offset < 8; ++offset) {
        auto shifted = makeFrame();
        const int sourceX = 160 + offset;
        const int sourceY = 180;
        require(cursor.draw(shifted, palette, viewport.x + sourceX,
                            viewport.y + sourceY, viewport),
                "cursor failed at source x bit offset " + std::to_string(offset));
        requireExactOverlay(shifted, cursor.image(), palette,
                            viewport.x + sourceX, viewport.y + sourceY);
    }

    for (const bool onPhase : {false, true}) {
        auto waitFrame = makeFrame();
        require(cursor.drawTextWait(waitFrame, palette, 75, 388, onPhase,
                                    viewport),
                "MSWWAT cursor failed at the lower-right source boundary");
        requireExactWaitOverlay(waitFrame, cursor.textWaitImage(onPhase), palette,
                                viewport.x + 75 * 8, viewport.y + 388);
    }

    auto diskWaitFrame = makeFrame();
    require(cursor.drawTextWait(diskWaitFrame, palette, 38, 225, false,
                                viewport),
            "WIDDISK MSWWAT OFF cursor was not drawn at the source anchor");
    requireExactWaitOverlay(diskWaitFrame, cursor.textWaitImage(false), palette,
                            viewport.x + 38 * 8, viewport.y + 225);
}

void testCursorUsesScreenLcdRanks() {
    const pm2::Pc98MouseCursor cursor;
    pm2::RetailPaletteState state;
    state.committedDisplay = makePalette();
    state.committedDisplay.hasSourceHsb = true;
    state.committedDisplay.sourceHsb.fill({20, 80, 70});
    const auto palette = pm2::resolve_pc98_display_palette(
        state, static_cast<int>(pm2::Pc98HardwareMode::Bw));
    const auto rankColor = pm2::pc98LcdRankToHostRgb8(pm2::pc98LcdLevel({20, 80, 70}));
    auto expected = palette;
    expected.colors.fill({rankColor.red, rankColor.green, rankColor.blue});

    constexpr pm2::PresentationInputViewport viewport{10, 20, 640, 400};
    auto frame = makeFrame();
    require(cursor.draw(frame, palette, 10, 20, viewport), "LCD pointer was not drawn");
    requireExactOverlay(frame, cursor.image(), expected, 10, 20);
    frame = makeFrame();
    require(cursor.drawTextWait(frame, palette, 38, 225, true, viewport),
            "LCD wait cursor was not drawn");
    requireExactWaitOverlay(frame, cursor.textWaitImage(true), expected,
                            viewport.x + 38 * 8, viewport.y + 225);
}

void testWaitCursorRightEdgeSpill() {
    const pm2::Pc98MouseCursor cursor;
    const auto palette = makePalette();
    constexpr pm2::PresentationInputViewport viewport{10, 20, 640, 400};
    auto actual = makeFrame();
    auto expected = actual;
    require(cursor.drawTextWait(actual, palette, 79, 100, true, viewport),
            "right-edge wait cursor was not drawn");
    const auto& bitmap = cursor.textWaitImage(true);
    int spilled = 0;
    for (int y = 0; y < 12; ++y) {
        for (int x = 0; x < 32; ++x) {
            const auto source = y * 32 + x;
            if (bitmap.alpha[source] == 0) continue;
            const int linear = (100 + y) * 640 + 632 + x;
            const int dx = viewport.x + linear % 640;
            const int dy = viewport.y + linear / 640;
            if (x >= 8) ++spilled;
            const auto color = palette.colors[bitmap.indexedPixels[source]];
            const auto offset = (dy * expected.width + dx) * 4U;
            expected.pixels[offset] = color.r;
            expected.pixels[offset + 1] = color.g;
            expected.pixels[offset + 2] = color.b;
            expected.pixels[offset + 3] = 255;
        }
    }
    require(spilled > 0, "fixture has no opaque right-edge spill pixels");
    require(actual.pixels == expected.pixels,
            "wait cursor disagrees with the four-byte source row transfer");
}

} // namespace

int main() {
    try {
        testRetailCursorClampsSpriteOriginAndPreservesMask();
        testCursorUsesScreenLcdRanks();
        testWaitCursorRightEdgeSpill();
        std::cout << "PASS retail pointer and MSWWAT cursor masks, blink phases, 8-way shift alignment, coordinate clamp, and viewport bounds\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "FAIL " << error.what() << '\n';
        return 1;
    }
}
