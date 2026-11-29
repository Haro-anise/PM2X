#pragma once

#include <cstdint>

namespace pm2 {

// XLINEMSK.ASM / XLINEOR.ASM. Emit planar byte offsets and bit positions.
// Inclusive lengths and the carry-or-zero test after SUB determine the runs.
template<class Plot>
void pc98SourceXline(std::uint16_t x, std::uint16_t y,
                     std::uint16_t endX, std::uint16_t endY, Plot plot) {
    using Word = std::uint16_t;
    const int sx = endX < x ? -1 : 1;
    const int sy = endY < y ? -1 : 1;
    const Word nx = static_cast<Word>(
        (endX < x ? x - endX : endX - x) + 1);
    const Word ny = static_cast<Word>(
        (endY < y ? y - endY : endY - y) + 1);
    const bool vertical = ny >= nx;
    const Word major = vertical ? ny : nx;
    const Word minor = vertical ? nx : ny;
    Word accumulator = major;
    // An x86 LOOP entered with CX=0 executes 65,536 iterations.
    const std::uint32_t count = major == 0 ? 65536U : major;
    for (std::uint32_t i = 0; i < count; ++i) {
        const Word offset = static_cast<Word>(
            static_cast<std::uint32_t>(y) * 80U + (x >> 3U));
        plot(offset, static_cast<unsigned>(x & 7U));
        const Word before = accumulator;
        accumulator = static_cast<Word>(accumulator - minor);
        if (before <= minor) {
            accumulator = static_cast<Word>(accumulator + major);
            if (vertical) x = static_cast<Word>(x + sx);
            else y = static_cast<Word>(y + sy);
        }
        if (vertical) y = static_cast<Word>(y + sy);
        else x = static_cast<Word>(x + sx);
    }
}

} // namespace pm2
