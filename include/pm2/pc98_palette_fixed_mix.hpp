#pragma once
#include <cstdint>

namespace pm2 {
// PLTEFC.ASM: PLTCPY_FLOT(1238-1287), PLTOL_DEV(1053-1118),
// PLT_MUL(603-655), PLTMIX(966-999). Independent caller must still
// establish the native AX/BX/CX/DX ABI before claiming EFC(15) parity.
// All intermediates model the 16-bit WORD register and memory slots.
inline std::uint16_t pc98PltMixComponentWord(
    std::uint16_t source, std::uint16_t destination,
    std::uint16_t proportion) noexcept {
    if (proportion == 0U) return source;
    const auto difference = static_cast<std::uint16_t>(destination - source);
    const auto shifted = static_cast<std::uint16_t>(
        static_cast<std::uint32_t>(difference) << 6U);
    const auto signedShifted = shifted < 0x8000U
        ? static_cast<std::int32_t>(shifted)
        : static_cast<std::int32_t>(shifted) - 65536;
    // The source uses CWD / IDIV STPDEV (signed quotient truncation to zero).
    const auto step = signedShifted / 20;
    // Word ADD on each step wraps; reduction before final logical SHR 6
    // is algebraically identical to the original 16-bit repeated ADDs.
    const auto startFixed = static_cast<std::uint16_t>(
        static_cast<std::uint32_t>(source) << 6U);
    const auto accumulator = static_cast<std::int64_t>(startFixed) +
        static_cast<std::int64_t>(step) * proportion;
    return static_cast<std::uint16_t>(accumulator) >> 6U;
}
} // namespace pm2
