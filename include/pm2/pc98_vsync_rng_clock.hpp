#pragma once

#include <cstdint>

namespace pm2 {
// KOSO2/V98TIMER.ASM: VSYNCR DW 0; interrupt INC VSYNCR;
// V98TMVRND reads VSYNCR unchanged. V98TMVCLR does NOT clear VSYNCR.
// This models the source run-counter (not the other VSYNCn wait counters).
struct Pc98VsyncRngClock {
    std::uint16_t vsyncr{};
    bool interruptRunning{true};
    void reset() noexcept { vsyncr=0; interruptRunning=true; }
    void advance(std::uint64_t irqCount) noexcept {
        if (interruptRunning)
            vsyncr = static_cast<std::uint16_t>(vsyncr + irqCount);
    }
    void tmvclr() noexcept {} // only VSYNCC, VSYNC2/3/4/6/7 cleared
    void tmvstp() noexcept { interruptRunning=false; }
    void tmvcnt() noexcept { interruptRunning=true; }
    std::uint16_t tmvrnd() const noexcept { return vsyncr; }
};
} // namespace pm2
