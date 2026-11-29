#pragma once
#include <algorithm>
#include <cstdint>
#include <optional>

namespace pm2 {

// RANDAM.ASM unsigned-word post-QRDGET transforms. Consumption of QRDGET
// and the two global DATA writes IRND/RNDOLD remain the caller's job.
inline std::uint16_t pc98RandamScaleWord(
    std::uint16_t maximum, std::uint16_t sample) noexcept {
    if (maximum <= 1U) return 1U;  // no QRDGET, RNDOLD not changed
    const auto limit = std::min<std::uint16_t>(maximum, 200U);
    const std::uint32_t divisor = 20000U / limit;
    const std::uint32_t numerator = (static_cast<std::uint32_t>(sample) - 1U) * 100U;
    const auto value = numerator / divisor + 1U;
    return static_cast<std::uint16_t>(std::min<std::uint32_t>(value, limit));
}

// RAND999X.ASM samples twice; the second sample's remainder on division by
// five picks the high 200-sized block. The 99900 dividend uses DX:AX=1:863Ch.
inline std::uint16_t pc98Rand999ScaleWord(
    std::uint16_t maximum, std::uint16_t first,
    std::uint16_t second) noexcept {
    if (maximum <= 1U) return maximum; // no QRDGET
    const auto limit = std::min<std::uint16_t>(maximum, 999U);
    const std::uint32_t wordRaw = (second % 5U) * 200U + first - 1U;
    const std::uint32_t divisor = 99900U / limit;
    const auto value = (wordRaw * 100U) / divisor;
    return static_cast<std::uint16_t>(std::min<std::uint32_t>(value, limit));
}

inline std::uint16_t pc98IrRand2SpanWord(
    std::uint16_t base, std::uint16_t maximum) noexcept {
    return static_cast<std::uint16_t>(maximum - base + 1U);
}

// BBCTOOL3.ASM IRNDPAR (lines 1159-1187): BX = (REG_BX << 1) in a
// 16-bit register, DX:AX = (unsigned REG_AX) * BX, and DIV 100 must
// produce a quotient that fits AX.  If it doesn't, the 8086 raises a
// divide error; report that source-visible failure rather than clamp.
inline std::optional<std::uint16_t> pc98IrndparSpanWord(
    std::uint16_t sourceValue, std::uint16_t sourcePercent) noexcept {
    const auto doubled = static_cast<std::uint16_t>(
        static_cast<std::uint32_t>(sourcePercent) << 1U);
    const auto product = static_cast<std::uint32_t>(sourceValue) * doubled;
    const auto quotient = product / 100U;
    if (quotient > 0xffffU) return std::nullopt; // source DIV fault
    return static_cast<std::uint16_t>(quotient);
}

// RAND999X returns AX; IRNDPAR then POP BX / SHR BX,1 / SUB AX,BX /
// ADD REG_AX,AX / signed JGE. All of these are WORD operations. This
// intentionally does not saturate or clamp intermediate values.
inline std::uint16_t pc98IrndparResultWord(
    std::uint16_t sourceValue, std::uint16_t span,
    std::uint16_t randomResult) noexcept {
    const auto subtracted = static_cast<std::uint16_t>(
        static_cast<std::uint32_t>(randomResult) - (span >> 1U));
    const auto updated = static_cast<std::uint16_t>(
        static_cast<std::uint32_t>(sourceValue) + subtracted);
    return (updated & 0x8000U) != 0U ? 0U : updated;
}

inline std::int32_t pc98SignedWordProjection(std::uint16_t bits) noexcept {
    return bits <= 0x7fffU ? static_cast<std::int32_t>(bits)
                         : static_cast<std::int32_t>(bits) - 65536;
}

} // namespace pm2
