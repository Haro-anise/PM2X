#include "pm2/pc98_palette.hpp"
#include "pm2/pc98_resource_catalog.hpp"

#include "pm2/error.hpp"

#include <limits>
#include <string>

namespace pm2 {
namespace {

constexpr std::array<std::size_t, 8> kLowHardwareColor{
    0, 9, 10, 11, 12, 13, 14, 15};
constexpr std::array<std::size_t, 8> kHighHardwareColor{
    8, 1, 2, 3, 4, 5, 6, 7};
constexpr std::uint32_t kUpperColor = 0x7fU;

std::uint16_t readLe16(std::span<const std::uint8_t> bytes,
                       std::size_t offset) {
    return static_cast<std::uint16_t>(bytes[offset]) |
           static_cast<std::uint16_t>(
               static_cast<std::uint16_t>(bytes[offset + 1U]) << 8U);
}

void validateHsb(Pc98Hsb color) {
    if (color.hue > 360U || color.saturation > 100U ||
        color.brightness > 100U) {
        throw Error("PC-98 H/S/B value is outside the original 0..360/0..100 domain");
    }
}

std::uint32_t divideRound100(std::uint32_t numerator) {
    const auto quotient = numerator / 100U;
    const auto remainder = numerator % 100U;
    return quotient + (remainder >= 50U ? 1U : 0U);
}

std::uint32_t divideRound6000Source(std::uint32_t numerator) {
    const auto quotient = numerator / 6000U;
    const auto remainder = numerator % 6000U;
    // The original DIV6000N macro increments at remainder >= 30. Preserve
    // this source threshold literally; replacing it with 3000 changes colors.
    return quotient + (remainder >= 30U ? 1U : 0U);
}

std::uint64_t nextPaletteRevision(std::uint64_t revision) {
    if (revision == std::numeric_limits<std::uint64_t>::max()) {
        throw Error("PC-98 palette revision counter exhausted");
    }
    return revision + 1U;
}

void validateRgb4(Pc98Rgb4 color) {
    if (color.red > 0x0fU || color.green > 0x0fU || color.blue > 0x0fU) {
        throw Error("PC-98 RGB4 palette component is outside 0..15");
    }
}

} // namespace

Pc98HsbPalette decodePc98HsbPalette(std::span<const std::uint8_t> bytes) {
    if (bytes.size() != 96U) {
        throw Error("PC-98 attr4 H/S/B palette must contain exactly 96 bytes");
    }

    Pc98HsbPalette result{};
    for (std::size_t group = 0; group < 8U; ++group) {
        const auto groupOffset = group * 2U;
        const Pc98Hsb low{readLe16(bytes, groupOffset),
                          readLe16(bytes, 16U + groupOffset),
                          readLe16(bytes, 32U + groupOffset)};
        const Pc98Hsb high{readLe16(bytes, 48U + groupOffset),
                           readLe16(bytes, 64U + groupOffset),
                           readLe16(bytes, 80U + groupOffset)};
        validateHsb(low);
        validateHsb(high);
        result[kLowHardwareColor[group]] = low;
        result[kHighHardwareColor[group]] = high;
    }
    return result;
}

Pc98Rgb4 pc98NormalAnalogRgb4(Pc98Hsb color) {
    validateHsb(color);
    const auto hue = static_cast<std::uint32_t>(color.hue);
    const auto saturation = static_cast<std::uint32_t>(color.saturation);
    const auto brightness = static_cast<std::uint32_t>(color.brightness);

    std::uint32_t sector = 5U;
    std::uint32_t delta = 360U - hue;
    if (hue < 60U) {
        sector = 0U;
        delta = hue;
    } else if (hue < 120U) {
        sector = 1U;
        delta = 120U - hue;
    } else if (hue < 180U) {
        sector = 2U;
        delta = hue - 120U;
    } else if (hue < 240U) {
        sector = 3U;
        delta = 240U - hue;
    } else if (hue < 300U) {
        sector = 4U;
        delta = hue - 240U;
    }

    const auto under = divideRound100((100U - saturation) * kUpperColor);
    const auto slide = under + divideRound6000Source(
        saturation * delta * kUpperColor);
    const auto upperBright = kUpperColor * brightness / 100U;
    const auto underBright = under * brightness / 100U;
    const auto slideBright = slide * brightness / 100U;

    std::uint32_t red = 0;
    std::uint32_t green = 0;
    std::uint32_t blue = 0;
    switch (sector) {
    case 0:
        red = upperBright; green = slideBright; blue = underBright;
        break;
    case 1:
        red = slideBright; green = upperBright; blue = underBright;
        break;
    case 2:
        red = underBright; green = upperBright; blue = slideBright;
        break;
    case 3:
        red = underBright; green = slideBright; blue = upperBright;
        break;
    case 4:
        red = slideBright; green = underBright; blue = upperBright;
        break;
    default:
        red = upperBright; green = underBright; blue = slideBright;
        break;
    }

    // DIV6000N can put `slide` one count above UPPER for low-saturation
    // colors. V98ADVPL.ASM's C1CLRSET divides by eight, then clips each
    // result >=16 to 15 before writing the four-bit PC-98 palette register.
    const auto toRgb4 = [](std::uint32_t component) {
        return static_cast<std::uint8_t>(
            std::min(component / 8U, std::uint32_t{15U}));
    };
    return {toRgb4(red), toRgb4(green), toRgb4(blue)};
}

Pc98Rgb4Palette pc98NormalAnalogPalette(const Pc98HsbPalette& source) {
    Pc98Rgb4Palette result{};
    for (std::size_t color = 0; color < result.size(); ++color) {
        result[color] = pc98NormalAnalogRgb4(source[color]);
    }
    return result;
}

std::uint8_t pc98LcdLevel(Pc98Hsb color) {
    validateHsb(color);
    const auto brightness = static_cast<unsigned>(color.brightness);
    const auto saturation = static_cast<unsigned>(color.saturation);
    const auto hue = static_cast<unsigned>(color.hue);

    unsigned cx = brightness > 11U ? (brightness - 11U) / 13U : 0U;
    cx = std::min(cx, 7U);

    // C1CLRSET_BW: contrast <= 5 at brightness >= 97 is white rank 7.
    if (saturation <= 5U && brightness >= 97U) return 7U;

    // The inclusive yellow window is forced to rank 6 at brightness >= 80.
    if (hue >= 50U && hue <= 90U && brightness >= 80U) return 6U;

    if (saturation >= 40U) {
        if (hue >= 180U && hue <= 300U) {
            return static_cast<std::uint8_t>(cx == 0U ? 0U : (cx >> 2U) + 1U);
        }
        return static_cast<std::uint8_t>(cx >> 1U);
    }

    if (cx == 0U) return 0U;
    return static_cast<std::uint8_t>(std::max(1U, cx - 1U));
}

Pc98Rgb8 pc98LcdRankToHostRgb8(std::uint8_t rank) {
    constexpr std::array<std::uint8_t, 8> kHostLevels{
        0U, 36U, 73U, 109U, 146U, 182U, 219U, 255U};
    if (rank >= kHostLevels.size()) {
        throw Error("PC-98 LCD rank is outside 0..7");
    }
    const auto level = kHostLevels[rank];
    return {level, level, level};
}

Pc98Rgb4 pc98HardwareRgb4(Pc98Hsb color, std::uint8_t hardwareColor, int mode) {
    if (hardwareColor > 15U) throw Error("PC-98 hardware color is outside 0..15");
    auto rgb = pc98NormalAnalogRgb4(color);
    if (mode == static_cast<int>(Pc98HardwareMode::Lsx386)) {
        const auto lsx = [](std::uint8_t value, std::uint8_t low,
                            std::uint8_t mid) {
            return value < low ? std::uint8_t{0}
                 : value < mid ? std::uint8_t{9} : std::uint8_t{15};
        };
        rgb.green = lsx(rgb.green, 8, 12);
        rgb.red = rgb.red < 11 ? 0 : 15;
        rgb.blue = rgb.blue < 12 ? 0 : 15;
        return rgb;
    }
    if (mode == static_cast<int>(Pc98HardwareMode::Digital)) {
        if (hardwareColor == 8U) return {9, 9, 9};
        return {static_cast<std::uint8_t>((hardwareColor & 2U) ? 15 : 0),
                static_cast<std::uint8_t>((hardwareColor & 4U) ? 15 : 0),
                static_cast<std::uint8_t>((hardwareColor & 1U) ? 15 : 0)};
    }
    if (mode == static_cast<int>(Pc98HardwareMode::Bw)) {
        const auto cx = pc98LcdLevel(color);
        return {static_cast<std::uint8_t>((cx & 2U) ? 15 : 0),
                static_cast<std::uint8_t>((cx & 4U) ? 15 : 0),
                static_cast<std::uint8_t>((cx & 1U) ? 15 : 0)};
    }
    return rgb;
}

Pc98Rgb4Palette pc98HardwarePalette(const Pc98HsbPalette& source, int mode) {
    Pc98Rgb4Palette result{};
    for (std::uint8_t i = 0; i < result.size(); ++i)
        result[i] = pc98HardwareRgb4(source[i], i, mode);
    return result;
}

void pc98WriteDirectDisplayColor(RetailPaletteState& palette,
                                 std::size_t colorIndex, Pc98Hsb sourceColor) {
    if (colorIndex >= 16U) throw Error("PC-98 direct palette code out of range");
    // Do NOT gate this write on the host's PT1 resource metadata.
    auto& display = palette.committedDisplay;
    if (!display.active || !display.hasSourceHsb) {
        // The source leaves the prior hardware registers alone until written;
        // the host initializes only the recorded output table metadata.
        display.active = true;
        display.hasSourceHsb = true;
        display.committedModes.fill(Pc98HardwareMode::Analog);
    }
    const auto mode = static_cast<int>(display.committedModes[colorIndex]);
    display.sourceHsb[colorIndex] = sourceColor;
    display.hardwareColors[colorIndex] = pc98HardwareRgb4(
        sourceColor, static_cast<std::uint8_t>(colorIndex), mode);
    const auto host = pc98Rgb4ToHostRgb8(display.hardwareColors[colorIndex]);
    display.colors[colorIndex] = Pc98Rgb{host.red, host.green, host.blue};
    display.lcdRanks[colorIndex] = mode == static_cast<int>(Pc98HardwareMode::Bw)
        ? pc98LcdLevel(sourceColor) : 0U;
}

void applyPc98PaletteOutputMode(Pc98PaletteTable& target, int mode) {
    if (!target.active || !target.hasSourceHsb) return;
    const auto hardwareMode = static_cast<Pc98HardwareMode>(mode);
    target.hardwareColors = pc98HardwarePalette(target.sourceHsb, mode);
    target.committedModes.fill(hardwareMode);
    for (std::size_t index = 0; index < target.colors.size(); ++index) {
        target.lcdRanks[index] = hardwareMode == Pc98HardwareMode::Bw
            ? pc98LcdLevel(target.sourceHsb[index]) : 0U;
        const auto host = pc98Rgb4ToHostRgb8(target.hardwareColors[index]);
        target.colors[index] = Pc98Rgb{host.red, host.green, host.blue};
    }
}

Pc98Rgb8 pc98Rgb4ToHostRgb8(Pc98Rgb4 color) {
    validateRgb4(color);
    return {static_cast<std::uint8_t>(color.red * 17U),
            static_cast<std::uint8_t>(color.green * 17U),
            static_cast<std::uint8_t>(color.blue * 17U)};
}

std::uint64_t Pc98PaletteState::commit(const Pc98Rgb4Palette& colors) {
    for (const auto color : colors) validateRgb4(color);
    const auto nextRevision = nextPaletteRevision(revision_);
    colors_ = colors;
    revision_ = nextRevision;
    active_ = true;
    return revision_;
}

std::uint64_t Pc98PaletteState::commitNormalAnalog(
    const Pc98HsbPalette& source) {
    return commit(pc98NormalAnalogPalette(source));
}

std::vector<Pc98Rgb4> Pc98PaletteState::resolveRgb4(
    std::span<const std::uint8_t> indexedPixels) const {
    if (!active_) throw Error("PC-98 palette resolve requires a committed palette");
    std::vector<Pc98Rgb4> result;
    result.reserve(indexedPixels.size());
    for (const auto index : indexedPixels) {
        if (index > 0x0fU) {
            throw Error("indexed pixel is outside the four-bit palette range");
        }
        result.push_back(colors_[index]);
    }
    return result;
}

std::vector<Pc98Rgb8> Pc98PaletteState::resolveHostRgb8(
    std::span<const std::uint8_t> indexedPixels) const {
    const auto rgb4 = resolveRgb4(indexedPixels);
    std::vector<Pc98Rgb8> result;
    result.reserve(rgb4.size());
    for (const auto color : rgb4) result.push_back(pc98Rgb4ToHostRgb8(color));
    return result;
}

} // namespace pm2
