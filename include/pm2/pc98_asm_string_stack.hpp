#pragma once

#include <cstdint>
#include <utility>

namespace pm2::asm98 {

// Direct translation of KOSO2/STRINGS.ASM:STRLENGTH, STRSETZ and
// KOSO/BBCTOOL.ASM:BBC_STRSTACK/STRSCLEAR. All addresses and loop counters
// are 8086 WORDs; reads/writes must refer to the *same mutable DS image*.
struct StringStackResult {
    std::uint16_t ax{}; // REG_AX: 0 success, 1 insufficient stack space
    std::uint16_t bx{}; // REG_BX: saved stack destination or NULSTRING
    std::uint16_t cursor{}; // STRINGSTACKPNT
    std::uint16_t sourceLength{}; // c_STRLENGTH, at most 255
    std::uint16_t bytesWritten{}; // c_STRSETZ, including NUL when encountered
};

// STRLENGTH: CX=256; AL=0; REPNE SCASB; NEG CX; ADD CX,256; DEC CX.
// If no NUL exists in the first 256 bytes, the returned length is 255,
// NOT the unbounded C++ string length.
template <class ReadByte>
std::uint16_t strlength256(std::uint16_t address, ReadByte&& read) {
    std::uint16_t length = 0;
    for (; length < 256; ++length) {
        if (read(static_cast<std::uint16_t>(address + length)) == 0)
            return length;
    }
    return 255;
}

// STRLENSPZ: returns at the first unsigned byte <= ASCII space (0x20),
// or 256 after an uninterrupted 256-byte scan. This is not strlen().
template <class ReadByte>
std::uint16_t strlenspz256(std::uint16_t address, ReadByte&& read) {
    for (std::uint16_t i = 0; i < 256; ++i) {
        if (read(static_cast<std::uint16_t>(address + i)) <= 0x20U)
            return i;
    }
    return 256;
}

// STRSETZ: source ES:[SI], destination DS:[DI]; CX is *remaining stack
// capacity*, not the reserved string length. It copies one byte before
// checking NUL, and decrements CX only on non-NUL bytes. With zero CX,
// the original LOOP would wrap to FFFF after its first non-NUL byte.
// That path is unreachable from the valid BBC_STRSTACK allocation.
template <class ReadByte, class WriteByte>
std::uint16_t strsetz(std::uint16_t source, std::uint16_t destination,
                      std::uint16_t capacity, ReadByte&& read,
                      WriteByte&& write) {
    std::uint16_t written = 0;
    auto remaining = capacity;
    for (;;) {
        const auto value = read(source);
        write(destination, value);
        ++written;
        if (value == 0) return written;
        source = static_cast<std::uint16_t>(source + 1);
        destination = static_cast<std::uint16_t>(destination + 1);
        remaining = static_cast<std::uint16_t>(remaining - 1);
        if (remaining == 0) return written;
    }
}

template <class ReadByte, class WriteByte, class Publish>
StringStackResult bbcStrstack(std::uint16_t source, std::uint16_t cursor,
                             std::uint16_t stackMaximum,
                             std::uint16_t stackBase,
                             std::uint16_t nullString,
                             ReadByte&& read, WriteByte&& write, Publish&& publish) {
    StringStackResult result{};
    result.cursor = cursor;
    result.sourceLength = strlength256(source, read);
    const auto required = static_cast<std::uint16_t>(result.sourceLength + 1);
    // SUB AX,STRINGSTACKPNT followed by *unsigned* CMP/JNBE.
    const auto remaining = static_cast<std::uint16_t>(stackMaximum - cursor);
    if (required > remaining) {
        result.ax = 1;
        result.bx = nullString;
        return result;
    }
    result.bx = static_cast<std::uint16_t>(stackBase + cursor);
    result.cursor = static_cast<std::uint16_t>(cursor + required);
    // REG_BX and STRINGSTACKPNT are written before STRSETZ in BBCTOOL.
    publish(result.bx, result.cursor);
    // The source STRSETZ sees preceding writes when the buffers alias.
    result.bytesWritten = strsetz(source, result.bx, remaining,
                                 std::forward<ReadByte>(read),
                                 std::forward<WriteByte>(write));
    return result;
}

template <class ReadByte, class WriteByte>
StringStackResult bbcStrstack(std::uint16_t source, std::uint16_t cursor,
                             std::uint16_t stackMaximum, std::uint16_t stackBase,
                             std::uint16_t nullString, ReadByte&& read, WriteByte&& write) {
    return bbcStrstack(source, cursor, stackMaximum, stackBase, nullString,
                       std::forward<ReadByte>(read), std::forward<WriteByte>(write),
                       [](std::uint16_t, std::uint16_t) {});
}

// BBC_STRSCLEAR: single MOV STRINGSTACKPNT,0; all other registers and bytes
// stay untouched.
inline std::uint16_t bbcStrsclear(std::uint16_t) noexcept { return 0; }

} // namespace pm2::asm98
