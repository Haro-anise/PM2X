#pragma once
#include "pm2/pc98_asm_define_scan.hpp"
#include <span>
#include <optional>

namespace pm2::asm98 {
// BBJUMP.ASM:63-180 and 207-256. Bounded virtual LBLBUFF, not a
// real-mode far segment. Mutable offsets are honored within each aperture.
inline void buildJumpTable(PmBasicGuestMemory& m, std::span<const std::uint8_t> source) {
    const auto start = m.read16(kPc98TextStartWord);
    const auto maxText = std::min<std::size_t>(65535U - start, 65500U);
    std::size_t size = 0;
    while (size < source.size() && size < maxText && source[size] != 0x1a && source[size] != 0) ++size;
    m.write16(kPc98TextLengthWord, static_cast<std::uint16_t>(size));
    m.write16(kPc98JumpLabelLengthWord, 0);
    m.write16(kPc98JumpAddressCountWord, 0);
    const auto nameOffset = m.read16(kPc98JumpLabelOffsetWord);
    const auto addrOffset = m.read16(kPc98JumpAddressOffsetWord);
    constexpr std::size_t namesBegin = 2U * kPc98JumpAddressCapacity;
    constexpr std::size_t end = namesBegin + kPc98JumpLabelCapacity;
    const bool valid = nameOffset >= namesBegin && nameOffset < end && addrOffset < namesBegin;
    const auto nameCap = valid ? std::min<std::size_t>(m.read16(kPc98JumpLabelSizeWord), end - nameOffset) : 0;
    const auto addrCap = valid ? std::min<std::size_t>(m.read16(kPc98JumpAddressMaximumWord), (namesBegin - addrOffset) / 2) : 0;
    std::size_t used = 0, count = 0;
    for (std::size_t i = 0; i < size; ++i) {
        if (source[i] != '*' || (i != 0 && i + 1 == size)) continue;
        auto line = i;
        while (line > 0 && (source[line-1] == ' ' || source[line-1] == '\t')) --line;
        // BBTEXT initializes the four bytes before TEXT_TOP to LF.
        if (line != 0 && source[line-1] != '\n') continue;
        m.write16(kPc98LabelPointerWord, static_cast<std::uint16_t>(start + i + 1));
        const auto rest = std::string_view(reinterpret_cast<const char*>(source.data() + i + 1), size - i - 1);
        DefinitionScan scan(rest, &m);
        const auto name = scan.symbol();
        if (used + name.size() + 2 > nameCap || count >= addrCap) {
            m.write16(kPc98FlagErrorWord, 105);
            break;
        }
        const auto lineAddress = static_cast<std::uint16_t>(start + line);
        m.write16(kPc98LabelPointerWord, lineAddress);
        m.write16(static_cast<PmGuestAddress>(kPc98JumpBufferAddress + addrOffset + 2*count), lineAddress);
        m.write16(kPc98JumpAddressCountWord, static_cast<std::uint16_t>(++count));
        const auto pos = kPc98JumpBufferAddress + nameOffset + used;
        m.write8(static_cast<PmGuestAddress>(pos), static_cast<std::uint8_t>(name.size()));
        for (std::size_t j = 0; j < name.size(); ++j)
            m.write8(static_cast<PmGuestAddress>(pos + 1 + j), static_cast<std::uint8_t>(name[j]));
        used += name.size() + 1;
        m.write16(kPc98JumpLabelLengthWord, static_cast<std::uint16_t>(used));
        i += name.size();
    }
    // BBJPGET_EXIT writes only the terminating zero, leaving stale tail bytes.
    if (valid && nameOffset + used < end)
        m.write8(static_cast<PmGuestAddress>(kPc98JumpBufferAddress + nameOffset + used), 0);
    m.write16(kPc98TextPointersWordAddress + 2, start);
}

struct JumpLookup { std::uint16_t record; std::uint16_t address; };
// JUMPTBL_SCH: length byte zero terminates; duplicate names return first hit.
// Caller supplies the already scanned/capitalized byte string.
inline std::optional<JumpLookup> lookupJumpTable(const PmBasicGuestMemory& m, std::string_view name) {
    constexpr std::size_t namesBegin = 2U * kPc98JumpAddressCapacity;
    constexpr std::size_t end = namesBegin + kPc98JumpLabelCapacity;
    std::size_t pos = m.read16(kPc98JumpLabelOffsetWord);
    const std::size_t addr = m.read16(kPc98JumpAddressOffsetWord);
    if (pos < namesBegin || pos >= end || addr >= namesBegin) return std::nullopt;
    for (std::size_t record = 0; pos < end && addr + 2*record + 2 <= namesBegin; ++record) {
        const auto n = m.read8(static_cast<PmGuestAddress>(kPc98JumpBufferAddress + pos++));
        if (n == 0 || pos + n > end) return std::nullopt;
        bool same = name.size() == n;
        if (same) for (std::size_t j = 0; j < n; ++j)
            if (m.read8(static_cast<PmGuestAddress>(kPc98JumpBufferAddress + pos+j)) != static_cast<std::uint8_t>(name[j])) { same = false; break; }
        if (same) return JumpLookup{static_cast<std::uint16_t>(record), m.read16(static_cast<PmGuestAddress>(kPc98JumpBufferAddress + addr + 2*record))};
        pos += n;
    }
    return std::nullopt;
}
} // namespace pm2::asm98
