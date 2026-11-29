#pragma once

#include <cstdint>
#include <optional>
#include <array>
#include "pm2/pc98_palette.hpp"
#include "pm2/pc98_asm_palette_tables.hpp"
#include <utility>

namespace pm2::asm98 {

using EfcWord = std::uint16_t;

// CPU registers at entry: deliberately distinct from PM-BASIC REG_AX etc.
// PM-BASIC REG_* is a separate guest DATA memory table, NOT these registers.
struct EfcCpuRegisters {
    EfcWord ax{}, bx{}, cx{}, dx{}, si{}, di{};
    EfcWord es{};
};

// BBCTOOL3.ASM EFC: MOV BX,REG_AX; CMP BX,26; JNB EXIT;
// SHL BX,1; CALL WORD PTR DS:JMP_PLTEFC[BX]. No EFC(15) argument wrapper.
inline std::optional<EfcWord> efcDispatch(
    EfcWord regAx, EfcCpuRegisters& cpu) noexcept {
    cpu.bx = regAx;
    if (cpu.bx >= 26U) return std::nullopt;
    cpu.bx = static_cast<EfcWord>(cpu.bx << 1U);
    return static_cast<EfcWord>(cpu.bx >> 1U);
}

// PLTEFC.ASM IED05EFC -> PLTINTSTP. The latter returns without touching
// general-purpose registers if STPOFF==1. Else it writes BX=OLCOLE and calls
// C1PLSET, which has its own CPU register effects. Do NOT assume that a
// PM-BASIC argument (REG_BX/REG_CX/REG_DX/REG_SI) is forwarded here.
template<class CallC1PlSet>
void ied05efc(EfcCpuRegisters& cpu, EfcWord& stpoff,
              EfcWord olcole, CallC1PlSet&& c1plset) {
    if (stpoff == 1U) return;
    stpoff = 1U;
    cpu.bx = olcole;
    std::forward<CallC1PlSet>(c1plset)(cpu);
}

struct PltmixEntryWords {
    EfcWord olcols{}, olcole{}, stcol{}, proprt{};
};

// PLTMIX prologue AFTER IED05EFC returns; all arguments are actual CPU
// registers at that instant. C1PLSET side effects are caller-supplied.
template<class CallC1PlSet>
PltmixEntryWords pltmixPrologue(EfcCpuRegisters& cpu, EfcWord& stpoff,
                                EfcWord previousEndPalette,
                                CallC1PlSet&& c1plset) {
    ied05efc(cpu, stpoff, previousEndPalette,
             std::forward<CallC1PlSet>(c1plset));
    return {cpu.ax, cpu.bx, cpu.dx, cpu.cx};
}

// BBCOMPIL.ASM:BBCLRUN_LOOPS, BBCLRUN_TAG_ASMCL01.  The native
// PM-BASIC REG_AX/REG_BX... variables are not the 8086 CPU registers.
// The 27-byte instruction table finds CODE01 call as its 17th item;
// REPNE SCASB leaves CX=27-17.  The source sets DX=DS before searching
// and then loads AX from the compiled function offset at ES:[DI].
inline constexpr EfcWord kRetailCode01EfcOffset = 0x082aU;
inline constexpr EfcWord kPmBasicTagCount = 27U;
inline constexpr EfcWord kPmBasicCode01TagIndex = 17U;

inline EfcCpuRegisters pmBasicCode01Call(EfcWord nativeFunctionOffset,
                                         EfcWord dataSegment,
                                         EfcCpuRegisters prior = {}) noexcept {
    prior.ax = nativeFunctionOffset;
    prior.cx = static_cast<EfcWord>(kPmBasicTagCount - kPmBasicCode01TagIndex);
    prior.dx = dataSegment;
    return prior;
}

// PLTSET.ASM:C1PLSET/PLSET8COL on the PC-98 normal analog path.
// This is the CPU register *epilogue*, not the palette-output routine.
// The palette writer runs separately and may touch hardware DACs.
// C1CLRVSET on PC-98 does not modify CPU registers; the last iteration
// has CX=0 and SI=16. A skipped last slot leaves AX equal to its color
// code; a non-skipped slot finishes in V98SETCLR:C1CLRSET with AX=CBLUE.
// DX is subsequently overwritten by C1PLSET's MOV DX,0. Other hardware
// modes require their own C1CLRSET branch (and are not modeled here).
inline EfcCpuRegisters c1plsetPc98AnalogCpuReturn(
    EfcCpuRegisters cpu, EfcWord paletteNumber,
    const Pc98HsbPalette& source,
    const std::array<EfcWord,16>& colorCodes,
    const std::array<EfcWord,16>& skipWords,
    std::optional<EfcWord> linkedPaletteSegment = std::nullopt) noexcept {
    constexpr auto lastSlot = std::size_t{15};
    const EfcWord lastCode = colorCodes[lastSlot];
    // Original CRTSKP is indexed by a COLOR NUMBER; this bounded host
    // model supports the normal 16-color domain, not adjacent DATA reads.
    if (lastCode < skipWords.size() && skipWords[lastCode] != 1U) {
        cpu.ax = pc98NormalAnalogRgb4(source[kSourcePaletteCodeOrder[lastSlot]]).blue;
    } else {
        cpu.ax = lastCode;
    }
    cpu.bx = paletteNumber; // PUSH BX / POP BX in C1PLSET
    // MOV AX,SEG PALET; MOV ES,AX is NOT balanced by an outer POP ES.
    // Its actual linked segment is unknown and must be supplied explicitly.
    if (linkedPaletteSegment) cpu.es = *linkedPaletteSegment;
    cpu.cx = 0;
    cpu.dx = 0;
    cpu.si = 16;
    cpu.di = static_cast<EfcWord>(paletteNumber * 4U + 2U);
    return cpu;
}

} // namespace pm2::asm98
