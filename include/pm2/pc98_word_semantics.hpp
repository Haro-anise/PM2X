#pragma once

#include <cstdint>
#include <array>
#include <string>

namespace pm2 {

// VALSTR in KOSO/BBCTOOL3.ASM copies REG_AX into the 16-bit DX word before
// DECSTR. DECSTR treats that word as unsigned. The host ABI carries registers
// in int32_t, so normalize to the source word before formatting.
inline std::string pc98ValstrUnsignedWord(std::int32_t sourceAx) {
    return std::to_string(static_cast<std::uint16_t>(sourceAx));
}

// UNITSTR.ASM UNIT_DATE_VAL_TO_STR copies the last 4/2/2 digits of
// MACLIB.ASM DECSTR's five-character zero-padded unsigned WORD result.
// A caller-provided buffer remains the guest STR_BUFF's 10+NUL image.
inline std::array<char, 11> pc98BirthdayStrBuffer(
    std::int32_t year, std::int32_t month, std::int32_t day) noexcept {
    std::array<char, 11> result{};
    const auto decimal = [](std::uint16_t word, unsigned divisor) -> char {
        return static_cast<char>('0' + ((word / divisor) % 10U));
    };
    const auto y = static_cast<std::uint16_t>(year);
    const auto m = static_cast<std::uint16_t>(month);
    const auto d = static_cast<std::uint16_t>(day);
    result[0] = decimal(y, 1000); result[1] = decimal(y, 100);
    result[2] = decimal(y, 10);   result[3] = decimal(y, 1);
    result[4] = '/';
    result[5] = decimal(m, 10);   result[6] = decimal(m, 1);
    result[7] = '/';
    result[8] = decimal(d, 10);   result[9] = decimal(d, 1);
    result[10] = '\0';
    return result;
}

} // namespace pm2
