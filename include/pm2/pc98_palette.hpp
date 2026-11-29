#pragma once

#include <array>
#include <cstdint>
#include <span>
#include <vector>

namespace pm2 {

struct Pc98PaletteTable;
struct RetailPaletteState;

struct Pc98Hsb {
    std::uint16_t hue{};
    std::uint16_t saturation{};
    std::uint16_t brightness{};
    bool operator==(const Pc98Hsb&) const = default;
};

struct Pc98Rgb4 {
    std::uint8_t red{};
    std::uint8_t green{};
    std::uint8_t blue{};
    bool operator==(const Pc98Rgb4&) const = default;
};

struct Pc98Rgb8 {
    std::uint8_t red{};
    std::uint8_t green{};
    std::uint8_t blue{};
    bool operator==(const Pc98Rgb8&) const = default;
};

using Pc98HsbPalette = std::array<Pc98Hsb, 16>;
using Pc98Rgb4Palette = std::array<Pc98Rgb4, 16>;

enum class Pc98HardwareMode : std::uint8_t { Analog = 0, Lsx386 = 1, Digital = 2, Bw = 3 };

// Decodes the attr4 payload layout H-low,S-low,V-low,H-high,S-high,V-high.
// Each block is eight little-endian u16 values. The returned array is indexed
// by the original hardware color number, after PLTTBL's low/high remapping.
Pc98HsbPalette decodePc98HsbPalette(std::span<const std::uint8_t> bytes);

// Integer-only SW_ANALOG=0 (normal analog) conversion from V98ADVPL.ASM.
Pc98Rgb4 pc98NormalAnalogRgb4(Pc98Hsb color);
Pc98Rgb4Palette pc98NormalAnalogPalette(const Pc98HsbPalette& source);
// Applies V98SETCLR's post-CHG2BRG output mode. Unknown mode values use the
// source's analog fallback; Digital and BW are indexed by hardware color number.
Pc98Rgb4 pc98HardwareRgb4(Pc98Hsb color, std::uint8_t hardwareColor,
                          int mode);
Pc98Rgb4Palette pc98HardwarePalette(const Pc98HsbPalette& source, int mode);
// Apply the source V98SETCLR output mode to a decoded palette table, keeping
// RGB4 registers, LCD ranks, and host RGB projections in sync.
void applyPc98PaletteOutputMode(Pc98PaletteTable& target, int mode);
// C1SETCLR/V98SETCLR: hardware output registers exist without a PT1 table.
// The PC-98 mode defaults to the normal analog path on an empty display.
void pc98WriteDirectDisplayColor(RetailPaletteState& palette,
                                 std::size_t colorIndex, Pc98Hsb sourceColor);
// Source C1CLRSET_BW's fixed-point brightness/contrast/hue conversion to the
// eight LCD rank registers (0..7). The host level map is a presentation
// policy; it does not replace the raw RGB4 register code.
std::uint8_t pc98LcdLevel(Pc98Hsb color);
Pc98Rgb8 pc98LcdRankToHostRgb8(std::uint8_t rank);

// Host output normalization proposal: each RGB4 nibble is multiplied by 17.
// This is a presentation policy, not an additional PC-98 hardware register.
Pc98Rgb8 pc98Rgb4ToHostRgb8(Pc98Rgb4 color);

// Committed indexed4 palette revision. A backend can compare revision() with
// its last resolved palette and refresh the full visible RGB output while the
// indexed surface remains unchanged.
class Pc98PaletteState {
public:
    bool active() const noexcept { return active_; }
    std::uint64_t revision() const noexcept { return revision_; }
    const Pc98Rgb4Palette& colors() const noexcept { return colors_; }

    std::uint64_t commit(const Pc98Rgb4Palette& colors);
    std::uint64_t commitNormalAnalog(const Pc98HsbPalette& source);
    std::vector<Pc98Rgb4> resolveRgb4(
        std::span<const std::uint8_t> indexedPixels) const;
    std::vector<Pc98Rgb8> resolveHostRgb8(
        std::span<const std::uint8_t> indexedPixels) const;

private:
    bool active_{};
    std::uint64_t revision_{};
    Pc98Rgb4Palette colors_{};
};

} // namespace pm2
