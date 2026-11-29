#pragma once
#include "pm2/pmbasic_guest_memory.hpp"
#include <span>
#include <string_view>
#include <algorithm>

namespace pm2::asm98 {
// BBCOMPIL 366-377, 3096-3121, 1556-1573. Only the two reserved
// virtual apertures are supported; do not guess a far-segment mapping.
inline bool beginCompileLine(PmBasicGuestMemory& m, std::span<const std::uint8_t> source,
                             std::uint16_t textPoint) {
    const auto size = m.read16(kPc98CompileSizeWord);
    const auto src = m.read16(kPc98CompileSourceWord);
    const auto bin = m.read16(kPc98CompileBinaryWord);
    if (!size || size > kPc98CompileCapacity || src != kPc98CompileSourceAddress ||
        bin != kPc98CompileBinaryAddress) return false;
    m.write16(kPc98CompileNowTextWord, textPoint);
    for (unsigned i=0; i<size; ++i) m.write8(src+i,0);
    m.write16(kPc98CompileLineLengthWord,0);
    unsigned n=0;
    while (n<size && n<source.size() && source[n]!='\r') {
        m.write8(src+n,source[n]); ++n;
        m.write16(kPc98CompileLineLengthWord,static_cast<std::uint16_t>(n));
    }
    // Real LINEGET moves TEXTPOFS to the CR; IR owns its runtime PC.
    for (unsigned i=0; i<size; ++i) m.write8(bin+i,0x0b);
    m.write16(kPc98CompileSourceCursorWord,src);
    m.write16(kPc98CompileBinaryCursorWord,bin);
    unsigned tabs=0;
    while (tabs<n && source[tabs]=='\t') { m.write8(bin+tabs,'\t'); ++tabs; }
    m.write16(kPc98CompileSourceCursorWord,src+tabs);
    m.write16(kPc98CompileBinaryCursorWord,bin+tabs);
    return true;
}
// Only call when all commands on the source line have been translated.
// CBINALEN is set at LINEALZE_EXIT, not on LINEALZE_ERROR.
inline bool finishCompileLine(PmBasicGuestMemory& m, std::span<const std::uint8_t> bytes,
                              std::size_t sourceConsumed) {
    const auto src=m.read16(kPc98CompileSourceWord), bin=m.read16(kPc98CompileBinaryWord);
    const auto size=m.read16(kPc98CompileSizeWord);
    if (bytes.size()>kPc98CompileStorage || sourceConsumed>size) return false;
    for (std::size_t i=0;i<bytes.size();++i) m.write8(bin+i,bytes[i]);
    m.write16(kPc98CompileSourceCursorWord,static_cast<std::uint16_t>(src+sourceConsumed));
    m.write16(kPc98CompileBinaryCursorWord,static_cast<std::uint16_t>(bin+bytes.size()));
    m.write16(kPc98CompileBinaryLengthWord,static_cast<std::uint16_t>(bytes.size()));
    return bytes.size()<=m.read16(kPc98CompileLineLengthWord);
}
} // namespace pm2::asm98
