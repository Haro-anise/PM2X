#pragma once

#include "pm2/pc98_palette.hpp"

#include <array>
#include <cstddef>
#include <cstdint>

namespace pm2::asm98 {

// PLTTBL.ASM:PHDP0L/PHDP0H. The first and second PLGET8COL/PLPUT8COL
// calls each reset SI and operate on eight contiguous WORDs.
inline constexpr std::array<std::uint16_t, 16> kSourcePaletteCodeOrder{
    0, 9, 10, 11, 12, 13, 14, 15, 8, 1, 2, 3, 4, 5, 6, 7};

struct C1PaletteRegisters {
    std::array<std::uint16_t, 16> code{}; // CRTCDE indexed by BP/2
    std::array<std::uint16_t, 16> hue{};  // CRTVEW
    std::array<std::uint16_t, 16> saturation{}; // CRTCNS
    std::array<std::uint16_t, 16> brightness{}; // CRTBRI
    std::uint16_t lastCode{};            // CLRCDE
    Pc98Hsb lastHsb{};                  // CLRVEW/CLRCNS/CLRBRI
};

// PLTSET.ASM:C1PLGET + PLGET8COL. Pure source-memory projection for the
// retail PALET slot layout. The PLTNUM WORD values are SHARED across
// tables and may change; changing one code does not move the HSB WORDs in
// the PLTOFS/PCNOFS/PBROFS slot. The caller owns the PALET segment.
// Each slot updates CLR* and the last slot's state is observable.
inline C1PaletteRegisters c1plget(const Pc98HsbPalette& palette,
                                  const std::array<std::uint16_t,16>& codes =
                                      kSourcePaletteCodeOrder) {
    C1PaletteRegisters out{};
    for (std::size_t slot = 0; slot < 16; ++slot) {
        const auto code = codes[slot];
        out.code[slot] = code;
        const auto& color = palette[kSourcePaletteCodeOrder[slot]];
        out.hue[slot] = color.hue;
        out.saturation[slot] = color.saturation;
        out.brightness[slot] = color.brightness;
        out.lastCode = code;
        out.lastHsb = color;
    }
    return out;
}

// PLTSET.ASM:C1PLPUT + PLPUT8COL. The original writes the global PLTNUM
// code table as well as the record's four separate WORD arrays. In native
// sourceHsb, entries use the original physical slot addresses; preserve
// those byte/WORD locations when the shared PLTNUM changes. Return the
// mutated shared code ordering alongside the destination color table.
// This routine makes the 16-item scan and final CLR* side effects explicit.
inline void c1plput(const C1PaletteRegisters& registers,
                    Pc98HsbPalette& palette,
                    std::array<std::uint16_t,16>& codes) {
    for (std::size_t slot = 0; slot < 16; ++slot) {
        const auto code = registers.code[slot];
        codes[slot] = code;
        palette[kSourcePaletteCodeOrder[slot]] = Pc98Hsb{registers.hue[slot],
                                registers.saturation[slot],
                                registers.brightness[slot]};
    }
}

// PLTSET.ASM:C1PL1PUT, PICTUER.ASM:PICTUR_20N. CX denotes the
// WORD POSITION inside the two eight-entry PALET blocks, NOT a hardware
// color number. PLTOFS/PCNOFS/PBROFS supply the actual array; PLTNUM is
// never read here. For retail's default block arrangement, position 1
// physically stores hardware color 9; position 9 stores hardware color 1.
// The retail code does not guard CX>=16; our bounded host representation
// intentionally leaves out-of-bounds PALET memory writes unmodeled.
inline bool c1pl1put(Pc98HsbPalette& palette,
                     std::uint16_t position, Pc98Hsb color) noexcept {
    if (position >= kSourcePaletteCodeOrder.size()) return false;
    const auto sourceArrayColor = kSourcePaletteCodeOrder[position];
    palette[sourceArrayColor] = color;
    return true;
}

// C1PLSET's PLSET8COL reads the HSB WORD at the PALET *slot* while
// reading the independently mutable shared PLTNUM value for its DAC code.
// A write is skipped only if CRTSKP[color] == 1. CLRCDE still updates
// for every code visited. This
// models the observable globals independently of host RGB conversion.
template <class WriteColor>
inline C1PaletteRegisters c1plset(
    const Pc98HsbPalette& palette,
    const std::array<std::uint16_t,16>& codes,
    const std::array<std::uint16_t,16>& crtskp,
    Pc98Hsb initiallySelected, WriteColor&& writeColor) {
    C1PaletteRegisters result{};
    result.lastHsb = initiallySelected;
    for (std::size_t slot=0; slot<16; ++slot) {
        const auto code=codes[slot];
        result.code[slot]=code;
        result.lastCode=code;
        if (crtskp[code] == 1) continue;
        const auto color=palette[kSourcePaletteCodeOrder[slot]];
        result.lastHsb=color;
        result.hue[slot]=color.hue;
        result.saturation[slot]=color.saturation;
        result.brightness[slot]=color.brightness;
        writeColor(code,color);
    }
    return result;
}

} // namespace pm2::asm98
