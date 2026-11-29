#pragma once

#include "pm2/pc98_asm_palette_tables.hpp"

#include <array>
#include <cstddef>
#include <cstdint>

namespace pm2::asm98 {

// PLTSET.ASM:ROTVEW/MLTCNS/MLTWHC/MLTBRI/MLTWHI.
// These are 8086 WORD registers, NOT unrestricted host integers. In each
// multiplier routine IMUL writes DX:AX and the immediately following CWD
// overwrites DX with the sign extension of the *low* AX word, before IDIV.
// Thus the effective dividend is signed(AX_low), not the original product.
struct PaletteEditWords {
    std::uint16_t rotation{};  // CRXVEW
    std::uint16_t contrast{100}; // CRXCNS
    std::uint16_t brightness{100}; // CRXBRI
    std::uint16_t white{};     // CRXWHI
};

constexpr std::int32_t signedColorWord(std::uint16_t word) noexcept {
    return word <= 0x7fffU ? static_cast<std::int32_t>(word)
                           : static_cast<std::int32_t>(word) - 65536;
}

constexpr std::uint16_t rotateHueWord(std::uint16_t ax,
                                       std::uint16_t rotation) noexcept {
    ax = static_cast<std::uint16_t>(ax + rotation);
    // Source uses JLE, a SIGNED conditional branch, not JBE.
    if (signedColorWord(ax) > 360) {
        ax = static_cast<std::uint16_t>(ax - 360U);
    }
    return ax;
}

constexpr std::uint16_t imulCwdIdiv100(std::uint16_t ax,
                                        std::uint16_t bx) noexcept {
    const auto product = signedColorWord(ax) * signedColorWord(bx);
    const auto low = static_cast<std::uint16_t>(product);
    // IMUL -> CWD -> IDIV 100. CWD discards the former DX/high product.
    const auto dividend = signedColorWord(low);
    return static_cast<std::uint16_t>(dividend / 100);
}

constexpr Pc98Hsb editPaletteColor(Pc98Hsb original,
                                    PaletteEditWords edit) noexcept {
    // The exact order of the original CALL instructions in PLPSET2.
    const auto hue = rotateHueWord(original.hue, edit.rotation);
    const auto saturation = imulCwdIdiv100(
        imulCwdIdiv100(original.saturation, edit.contrast),
        static_cast<std::uint16_t>(100U - edit.white));
    const auto brightness = static_cast<std::uint16_t>(
        imulCwdIdiv100(imulCwdIdiv100(original.brightness, edit.brightness),
                       static_cast<std::uint16_t>(100U - edit.white)) + edit.white);
    return Pc98Hsb{hue, saturation, brightness};
}

// Full C1PLPSET/PLPSET8COL transcription: the original executes two eight-slot
// loops; each reloads SI=0, and reads PLTNUM in the physical order in PLTTBL.
// CRTSKP is addressed by software color number, not the loop slot. CLRCDE
// changes even on a skipped slot; the other CLR globals remain unchanged.
// The callback is the actual C1SETCLR / V98SETCLR hardware register write.
template <class WriteColor>
inline C1PaletteRegisters c1plpset(
    const Pc98HsbPalette& source,
    PaletteEditWords edit,
    const std::array<std::uint16_t, 16>& codes,
    const std::array<std::uint16_t, 16>& crtskp,
    Pc98Hsb previousClr,
    WriteColor&& writeColor) {
    C1PaletteRegisters out{};
    out.lastHsb = previousClr;
    for (std::size_t half=0; half<2; ++half) {
        for (std::size_t si=0; si<8; ++si) {
            const auto slot = half*8U + si;
            const auto code = codes[slot];
            out.code[slot] = code;
            out.lastCode = code;
            if (crtskp[code] == 1) continue;
            const auto result = editPaletteColor(source[kSourcePaletteCodeOrder[slot]], edit);
            out.hue[slot] = result.hue;
            out.saturation[slot] = result.saturation;
            out.brightness[slot] = result.brightness;
            out.lastHsb = result;
            writeColor(code, result);
        }
        // Original C1CLRVSET runs after EACH group. On PC-98 its
        // GRPPLT.ASM branch is a no-op RET; PC/AT has a VGA commit.
    }
    return out;
}

} // namespace pm2::asm98
