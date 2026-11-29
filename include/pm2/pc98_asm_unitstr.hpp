#pragma once

#include <array>
#include <cstdint>
#include <string>
#include <utility>

namespace pm2::asm98 {

using StringWord = std::uint16_t;

// KOSO2/MACLIB.ASM DECSTR: writes a 5-digit unsigned WORD into BUFFER,
// with a trailing NUL.  Mirrors successive SUB DX,CX (10000,1000,100,10)
// and final DL rather than formatting a signed host integer.
inline std::array<char, 6> decstr(StringWord dx) noexcept {
    std::array<char, 6> out{};
    const std::array<StringWord, 4> denominators{10000, 1000, 100, 10};
    for (unsigned index = 0; index < 4U; ++index) {
        const StringWord divisor = denominators[index];
        unsigned digit = 0;
        while (dx >= divisor) {
            dx = static_cast<StringWord>(dx - divisor);
            ++digit;
        }
        out[index] = static_cast<char>('0' + digit);
    }
    out[4] = static_cast<char>('0' + dx);
    out[5] = '\0';
    return out;
}

// MACLIB.ASM STRZTS + STRSPL: replace all leading zeros except last digit
// with spaces; then copy the non-space tail toward the start and NUL-terminate.
inline std::string valstr(StringWord ax) {
    auto buffer = decstr(ax);
    std::size_t first = 0;
    while (first + 1U < 5U && buffer[first] == '0') {
        buffer[first++] = ' ';
    }
    return std::string(buffer.data() + first, 5U - first);
}

// Exact final write prefix of MACLIB.ASM DECSTR/STRZTS/STRSPL/SIGSTR.
// Embedded NUL and bytes after it are significant guest DATA, not padding.
enum class DecimalBufferMode { Raw, Spaced, Compact, SignedCompact };
inline std::string decimalBufferWrites(StringWord word, DecimalBufferMode mode) {
    const bool negative = mode == DecimalBufferMode::SignedCompact && (word & 0x8000U);
    const auto digits = decstr(negative ? static_cast<StringWord>(0U-word) : word);
    std::string bytes(digits.data(), digits.size());
    if (mode == DecimalBufferMode::Raw) return bytes;
    std::size_t first = 0;
    while (first < 4 && bytes[first] == '0') bytes[first++] = ' ';
    if (mode == DecimalBufferMode::Spaced) return bytes;
    for (std::size_t i=0; i<5-first; ++i) bytes[i]=bytes[first+i];
    bytes[5-first]='\0';
    if (mode == DecimalBufferMode::Compact) return bytes;
    // SIGSTR shifts three WORDs right by one, from high to low, then
    // writes sign and NUL at offset 6. Its callers STRSPL once more.
    bytes.resize(7);
    for (std::size_t i=6; i>0; --i) bytes[i]=bytes[i-1];
    bytes[0]=negative ? '-' : ' ';
    bytes[6]='\0';
    if (!negative) {
        const auto end=bytes.find('\0');
        for (std::size_t i=0; i<end-1; ++i) bytes[i]=bytes[i+1];
        bytes[end-1]='\0';
    }
    return bytes;
}

// WIDFREAM.ASM STATUS_PAR overwrites BUFFER[5..6] with '%' and NUL;
// STATUS_VAL only performs DECSTR/STRZTS. The source then converts the
// last three (percent) or four (point) digit positions, including spaces.
inline std::string statusDecimalBufferWrites(StringWord word, bool percent) {
    auto bytes = decimalBufferWrites(word, DecimalBufferMode::Spaced);
    if (percent) { bytes[5] = '%'; bytes.push_back('\0'); }
    return bytes;
}
inline std::string statusFullWidth(const std::string& bytes, bool percent) {
    std::string result;
    for (std::size_t i = percent ? 2U : 1U; i < bytes.size() && bytes[i]; ++i) {
        const char ch = bytes[i];
        if (ch == ' ') result += "\x81\x40";
        else if (ch == '%') result += "\x81\x93";
        else if (ch >= '0' && ch <= '9') {
            result += static_cast<char>(0x82);
            result += static_cast<char>(0x4f + ch - '0');
        }
    }
    return result;
}

// KOSO6/UNITSTR.ASM UNIT_DATE_VAL_TO_STR copies fixed *byte offsets* from
// DECSTR's 5 characters; it does NOT clamp months, days, or years.
inline std::array<char, 11> unitDateValToStr(
    StringWord year, StringWord month, StringWord date) noexcept {
    const auto yy = decstr(year);
    const auto mm = decstr(month);
    const auto dd = decstr(date);
    std::array<char, 11> out{};
    for (unsigned i = 0; i != 4; ++i) out[i] = yy[i + 1U];
    out[4] = '/';
    out[5] = mm[3]; out[6] = mm[4];
    out[7] = '/';
    out[8] = dd[3]; out[9] = dd[4];
    out[10] = '\0';
    return out;
}

// KOSO/BBCTOOL.ASM BBC_STRCOPY: c_STRLENGTH -> CX, then REP MOVSB, followed
// by MOV BYTE PTR ES:[DI],0. Reads and writes one byte at a time, so forward
// overlap produces exactly the source 8086 result (not memmove or a snapshot).
// Caller supplies DS/ES memory semantics; segment is the same in the source.
template<class ReadByte, class WriteByte>
void bbcStrcopy(StringWord source, StringWord destination,
                StringWord length, ReadByte&& readByte, WriteByte&& writeByte) {
    for (std::uint32_t i = 0; i < length; ++i) {
        const StringWord si = static_cast<StringWord>(source + i);
        const StringWord di = static_cast<StringWord>(destination + i);
        const auto value = readByte(si);
        writeByte(di, value);
    }
    writeByte(static_cast<StringWord>(destination + length), std::uint8_t{0});
}

} // namespace pm2::asm98
