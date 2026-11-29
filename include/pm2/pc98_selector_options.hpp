#pragma once

#include "pm2/pmbasic_guest_memory.hpp"

#include <algorithm>
#include <string>
#include <string_view>
#include <vector>

namespace pm2 {

// KS2TBL.ASM ATMTABLE_MAX=20; WIDSLCT.ASM WIDSLCKANI scans at
// most 160 bytes before recording the next address. LENGTH_ATM scans
// up to 256 bytes for EOS and comma independently, returning min-1.
inline constexpr std::size_t kPc98SelectorMaxOptions = 20;
inline constexpr std::size_t kPc98SelectorScanBytes = 160;
inline constexpr std::size_t kPc98SelectorLengthLimit = 255;
inline constexpr std::size_t kPc98RpgSelectorCopyBytes = 128;

inline std::string readPc98SelectorPacked(const PmBasicGuestMemory& memory,
                                          PmGuestAddress address, bool rpg) {
    // MUSYAE.GET_STRING copies 128 bytes into STR_BUFFER followed by
    // two zero bytes. Ordinary WIDSLC2 uses DS:SI directly. Do not
    // emulate a wrapping read past the host DATA image.
    const auto limit = rpg ? kPc98RpgSelectorCopyBytes :
        kPc98SelectorMaxOptions * kPc98SelectorScanBytes + kPc98SelectorLengthLimit;
    return memory.readCString(address, std::min(limit,
        PmBasicGuestMemory::kByteSize - static_cast<std::size_t>(address)));
}

inline std::vector<std::string> parsePc98SelectorOptions(std::string_view packed) {
    packed = packed.substr(0, packed.find('\0'));
    std::vector<std::string> rows;
    if (packed.empty()) return rows;
    std::size_t start = 0;
    while (rows.size() < kPc98SelectorMaxOptions) {
        const auto rest = packed.substr(start);
        const auto delimiter = rest.find(',');
        // STRLENGTH is separate from the 160-byte address scan.
        const auto length = std::min({rest.size(), delimiter,
                                     kPc98SelectorLengthLimit});
        rows.emplace_back(rest.substr(0, length));
        const auto scan = std::min(rest.size(), delimiter);
        if (scan < kPc98SelectorScanBytes) {
            if (scan == rest.size()) break; // encountered EOS
            start += scan + 1;              // consumed comma
        } else {
            start += kPc98SelectorScanBytes;
        }
    }
    return rows;
}

} // namespace pm2
