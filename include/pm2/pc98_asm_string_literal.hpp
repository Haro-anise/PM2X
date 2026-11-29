#pragma once

#include <cstdint>
#include <string>
#include <string_view>

namespace pm2::asm98 {

// BBCOMPIL.ASM:2245–2279,2923–2959; BBASYS.ASM:BBSJISCHK.
// DX is checked BEFORE consuming a byte/pair. Only DL is emitted as the
// tag length, so a final pair at offset 254 produces a wrapped zero count.
struct CompiledLiteral {
    std::string payload;
    std::size_t consumed{};
    bool lengthStop{};
    bool incompletePair{};
    std::uint8_t encodedLength() const { return static_cast<std::uint8_t>(payload.size()); }
};
inline bool bbsjisLead(std::uint8_t b) {
    return (b >= 0x81 && b <= 0x9f) || (b >= 0xe0 && b <= 0xfc);
}
inline CompiledLiteral compileQuotedLiteral(std::string_view token, bool call) {
    CompiledLiteral out;
    if (token.empty()) return out;
    const auto delimiter = token.front();
    out.consumed = 1;
    for (;;) {
        if (out.payload.size() > 254) { out.lengthStop = true; break; }
        if (out.consumed >= token.size()) break;
        const auto b = static_cast<std::uint8_t>(token[out.consumed]);
        if (bbsjisLead(b)) {
            if (out.consumed + 1 >= token.size()) { out.incompletePair = true; break; }
            out.payload.append(token.substr(out.consumed, 2));
            out.consumed += 2;
            continue;
        }
        ++out.consumed;
        if (b == static_cast<std::uint8_t>(delimiter) || b == 0 || (call && b == '\r')) break;
        out.payload.push_back(static_cast<char>(b));
    }
    return out;
}
} // namespace pm2::asm98
