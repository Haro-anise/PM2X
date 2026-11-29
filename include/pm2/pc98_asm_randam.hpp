#pragma once

#include <cstdint>
#include <optional>
#include <utility>

namespace pm2::asm98 {

using Word = std::uint16_t;
using DoubleWord = std::uint32_t;

// Fully translated 8086 RANDAM.ASM service results.  These CPU registers are
// NOT PM-BASIC's REG_AX/REG_BX; the native adapter translates only observable
// return values back into the scripting ABI.
struct RandomCallResult {
    Word ax{};
    Word irnd{};
    Word rndold{};
    bool writesRndold{};
    std::uint32_t samplesConsumed{};
};

// KOSO2/RANDAM.ASM RANDAM PROC (lines 39..86):
// 1. CX=AX; short-circuit CX<=1 without fetching from QRDGET.
// 2. CX=min(CX,200), BX=20000/CX via 16-bit unsigned DIV.
// 3. AX=(((QRDGET()-1)*100)/BX)+1 via unsigned MUL/DIV.
// 4. Clamp AX to CX; retry on zero, then write RNDOLD and IRND.
// The source's RNDOLD-equality rejection branch is commented out.
template<class ReadSample>
RandomCallResult randam(Word inputAx, ReadSample&& readSample) {
    RandomCallResult result{};
    Word cx = inputAx;
    if (cx <= 1U) {  // unsigned JBE RANDAM_3
        result.ax = 1U;
        result.irnd = 1U;
        return result; // RNDOLD was NOT written
    }
    while (true) {
        // PUSH CX / CALL QRDGET / MOV BP,AX / POP CX
        const Word sample = static_cast<Word>(readSample());
        ++result.samplesConsumed;
        if (cx > 200U) cx = 200U;
        // DX:AX = 0000:4e20h and unsigned DIV CX, quotient in AX.
        const Word bucket = static_cast<Word>(20000U / cx);
        const Word axMinusOne = static_cast<Word>(sample - 1U);
        const DoubleWord product = static_cast<DoubleWord>(axMinusOne) * 100U;
        // MUL BX returns DX:AX; no 16-bit truncation before DIV BX.
        Word ax = static_cast<Word>(product / bucket);
        ax = static_cast<Word>(ax + 1U);
        if (ax > cx) ax = cx;
        if (ax == 0U) continue; // J(E) RANDAM_SRT
        result.ax = ax;
        result.irnd = ax;
        result.rndold = ax;
        result.writesRndold = true;
        return result;
    }
}

// KOSO2/RANDAM.ASM RAND999X PROC (lines 94..146):
// QRDGET is called twice; DX:AX division by 5 supplies second % 5.
// DX:AX=0001:863Ch is 99900; the final MUL 100/DIV is unsigned.
template<class ReadSample>
RandomCallResult rand999x(Word inputAx, ReadSample&& readSample) {
    RandomCallResult result{};
    Word cx = inputAx;
    if (cx <= 1U) { // unsigned JBE RAND999X_3
        result.ax = cx;
        result.irnd = cx;
        return result; // does not change RNDOLD or consume samples
    }
    const Word first = static_cast<Word>(readSample());
    const Word second = static_cast<Word>(readSample());
    result.samplesConsumed += 2U;
    // MOV BX,5; MOV DX,0; DIV BX (remainder in DX).
    const Word highBlock = static_cast<Word>(second % 5U);
    // MOV BX,200; MUL BX; DEC BP; ADD AX,BP.
    const Word bpMinusOne = static_cast<Word>(first - 1U);
    const Word combined = static_cast<Word>(
        static_cast<DoubleWord>(highBlock) * 200U + bpMinusOne);
    if (cx > 999U) cx = 999U;
    // MOV DX,1; MOV AX,863Ch; DIV CX. quotient goes in BX.
    const Word bucket = static_cast<Word>(99900U / cx);
    const DoubleWord product = static_cast<DoubleWord>(combined) * 100U;
    Word ax = static_cast<Word>(product / bucket);
    if (ax > cx) ax = cx;
    result.ax = ax;
    result.irnd = ax;
    result.rndold = ax;
    result.writesRndold = true;
    return result;
}

// KOSO/BBCTOOL3.ASM IRAND2 PROC: MAX-BASE+1 is calculated as WORD,
// followed by RANDAM. REG_AX is updated using WORD ADD, while IRND continues
// to expose the *unshifted* RANDAM output.
template<class ReadSample>
RandomCallResult irand2(Word base, Word maximum, ReadSample&& readSample) {
    const Word span = static_cast<Word>(maximum - base + 1U);
    auto call = randam(span, std::forward<ReadSample>(readSample));
    call.ax = static_cast<Word>(base + static_cast<Word>(call.ax - 1U));
    return call;
}

// KOSO/BBCTOOL3.ASM IRNDPAR PROC: SHL BX,1 is a 16-bit operation, whereas
// MUL produces a 32-bit DX:AX dividend. A DIV quotient wider than AX traps
// *before* any QRDGET. Returns nullopt to expose that original divide error.
template<class ReadSample>
std::optional<RandomCallResult> irndpar(
    Word sourceValue, Word sourcePercent, ReadSample&& readSample) {
    const Word doubled = static_cast<Word>(sourcePercent << 1U);
    const DoubleWord product = static_cast<DoubleWord>(sourceValue) * doubled;
    const DoubleWord quotient = product / 100U;
    if (quotient > 0xffffU) return std::nullopt;
    const Word span = static_cast<Word>(quotient);
    auto call = rand999x(span, std::forward<ReadSample>(readSample));
    // POP BX / SHR BX,1 / SUB AX,BX / ADD REG_AX,AX.
    const Word offset = static_cast<Word>(call.ax - (span >> 1U));
    Word regAx = static_cast<Word>(sourceValue + offset);
    // CMP REG_AX,0 / JGE is a *signed* 8086 branch.
    if ((regAx & 0x8000U) != 0U) regAx = 0U;
    call.ax = regAx;
    return call;
}

} // namespace pm2::asm98
