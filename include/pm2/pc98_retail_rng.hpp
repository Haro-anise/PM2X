#pragma once

#include <cstdint>
#include <utility>

namespace pm2 {

// RANDAM.ASM: RNDPNT starts at FFFFh, RNDOFS at zero. QRDGET reads a
// fresh 16-bit VSYNCR timer value before the first sample and on exhaustion.
// No host random engine and no wrapping table index without reseeding.
struct Pc98RetailRng {
    std::uint16_t pointer{0xffffU};
    std::uint16_t offset{};

    void reset() noexcept { pointer = 0xffffU; offset = 0U; }
    // Literal C++ translation of RANDAM.ASM CMDRDI (source lines 183..193).
    // AX is an unsigned 8086 WORD; source loops on JB/ SUB until AX < 200.
    void cmdrdi(std::uint16_t ax) noexcept {
        while (ax >= 200U) ax = static_cast<std::uint16_t>(ax - 200U);
        offset = ax;
        pointer = 0U;
    }

    // RANDAM_STR calls TMVRND and then CMDRDI; even a half-consumed table
    // is explicitly restarted. start() retains the old host adapter API.
    void start(std::uint16_t vsyncr) noexcept { cmdrdi(vsyncr); }

    template<class Table, class ReadVsync>
    std::uint16_t qrdget(const Table& table, ReadVsync&& readVsync) {
        if (pointer >= 200U) {
            // QRDGET: RNDPNT=0; CALL TMVRND; CALL CMDRDI.
            cmdrdi(static_cast<std::uint16_t>(std::forward<ReadVsync>(readVsync)()));
        }
        const std::uint16_t raw = static_cast<std::uint16_t>(table[pointer]);
        std::uint16_t value = static_cast<std::uint16_t>(raw + offset);
        // QRDGET4 is JLE, not JB: 200 must remain 200, not become 1.
        while (value > 200U) value = static_cast<std::uint16_t>(value - 200U);
        if (value == 0U) value = 1U;
        // INC RNDPNT occurs at QRDGET6 after the final adjustment.
        pointer = static_cast<std::uint16_t>(pointer + 1U);
        return value;
    }

    // ABI-compatibility adapter for callers predating this source translation.
    template<class Table, class ReadVsync>
    std::uint16_t next(const Table& table, ReadVsync&& readVsync) {
        return qrdget(table, std::forward<ReadVsync>(readVsync));
    }
};

} // namespace pm2
