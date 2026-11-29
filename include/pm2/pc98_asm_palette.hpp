#pragma once

#include <array>
#include <cstdint>
#include <cstddef>
#include <optional>

namespace pm2::asm98 {

using PaletteWord = std::uint16_t;

// PLTEFC.ASM PLTCPY_FLOT, PLTOL_DEV and PLT_MUL are *three distinct*
// procedures. Keep the source's 16-bit intermediate word slots visible.
struct PaletteFixedChannel {
    PaletteWord flot{};  // CRT*_*FLOT, fixed point x64, 16-bit
    PaletteWord step{};  // CR*_STEP, signed 16-bit quotient stored as bits
    PaletteWord value{}; // CRTVEW/CRTCNS/CRTBRI, logical SHR 6
};

inline std::int32_t signedWord(PaletteWord value) noexcept {
    return value <= 0x7fffU ? static_cast<std::int32_t>(value)
                            : static_cast<std::int32_t>(value) - 65536;
}

// PLTCPY_FLOT: six SHL AX,1 before STOSW, with WORD truncation.
inline PaletteFixedChannel pltcpyFlot(PaletteWord source) noexcept {
    return {static_cast<PaletteWord>(static_cast<std::uint32_t>(source) << 6U),
            0U, source};
}

// PLTOL_DEV: SUB AX,[initial] / SHL x6 / CWD / signed IDIV STPDEV.
// nullopt represents DIV-by-zero or quotient-out-of-word-range fault.
inline std::optional<PaletteWord> pltolDev(
    PaletteWord current, PaletteWord initial, PaletteWord stpdev) noexcept {
    if (stpdev == 0U) return std::nullopt;
    const PaletteWord difference = static_cast<PaletteWord>(current - initial);
    const PaletteWord shifted = static_cast<PaletteWord>(
        static_cast<std::uint32_t>(difference) << 6U);
    const std::int32_t divisor = signedWord(stpdev);
    const std::int32_t quotient = signedWord(shifted) / divisor;
    if (quotient < -32768 || quotient > 32767) return std::nullopt;
    return static_cast<PaletteWord>(quotient);
}

// PLT_MUL: ADD [FLOT],[STEP] as a WORD; then six logical SHR operations.
inline void pltMul(PaletteFixedChannel& channel) noexcept {
    channel.flot = static_cast<PaletteWord>(channel.flot + channel.step);
    channel.value = static_cast<PaletteWord>(channel.flot >> 6U);
}

// Numeric portion of PLTMIX / PLTOL. The caller must handle C1PLGET,
// C1PLPUT, PLTINTSTP, REG_* versus CPU registers, and table aliasing.
inline std::optional<PaletteWord> pltMixComponent(
    PaletteWord source, PaletteWord destination,
    PaletteWord proportion, PaletteWord stpdev = 20U) noexcept {
    if (proportion == 0U) return source; // PLTMIX skips all endpoint reads
    PaletteFixedChannel channel = pltcpyFlot(source);
    const auto step = pltolDev(destination, source, stpdev);
    if (!step) return std::nullopt;
    channel.step = *step;
    do {
        pltMul(channel);
        proportion = static_cast<PaletteWord>(proportion - 1U);
    } while (proportion != 0U);
    return channel.value;
}

struct Palette16Hsb {
    std::array<PaletteWord, 16> hue{}, saturation{}, brightness{};
};

struct PaletteFixed16 {
    std::array<PaletteFixedChannel, 16> hue{}, saturation{}, brightness{};
    PaletteWord proprt{};
};

inline std::optional<PaletteFixed16> preparePaletteMix(
    const Palette16Hsb& start, const Palette16Hsb& end,
    PaletteWord ratio, PaletteWord stpdev = 20U) noexcept {
    PaletteFixed16 out{};
    out.proprt = ratio;
    if (ratio == 0U) {
        for (std::size_t i = 0; i < 16; ++i) {
            out.hue[i].value = start.hue[i];
            out.saturation[i].value = start.saturation[i];
            out.brightness[i].value = start.brightness[i];
        }
        return out;
    }
    for (std::size_t i = 0; i < 16; ++i) {
        auto prepare = [&](PaletteWord a, PaletteWord b,
                           PaletteFixedChannel& channel) -> bool {
            channel = pltcpyFlot(a);
            const auto step = pltolDev(b, a, stpdev);
            if (!step) return false;
            channel.step = *step;
            return true;
        };
        if (!prepare(start.hue[i], end.hue[i], out.hue[i]) ||
            !prepare(start.saturation[i], end.saturation[i], out.saturation[i]) ||
            !prepare(start.brightness[i], end.brightness[i], out.brightness[i]))
            return std::nullopt;
    }
    return out;
}

inline void pltMul16(PaletteFixed16& state) noexcept {
    for (unsigned i = 0; i < 16; ++i) {
        pltMul(state.hue[i]);
        pltMul(state.saturation[i]);
        pltMul(state.brightness[i]);
    }
    state.proprt = static_cast<PaletteWord>(state.proprt - 1U);
}

} // namespace pm2::asm98
