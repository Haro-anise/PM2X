#pragma once
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>

namespace pm2::source98 {
// Exact 27-byte ordered BBCLRUN dispatch table:
// original PM2/KOSO/BBCOMPIL.ASM:IF_INSTRACTION_TBL.
// Order is not numerical, and must never be inferred from TAG_* values.
inline constexpr std::array<std::uint8_t,27> kBbcTagDispatchTable{{
    0x17, // MEM
    0x06, // MEMINC
    0x07, // MEMDEC
    0x16, // IMMADD
    0x18, // IMMSUB
    0x1d, // IMMMUL
    0x1e, // IMMDIV
    0x1f, // IMMEQU
    0x01, // MEMEQU
    0x02, // MEMADD
    0x03, // MEMSUB
    0x04, // MEMMUL
    0x05, // MEMDIV
    0x12, // EXTEND
    0x0c, // DIM
    0x10, // ASMCALL (CODE)
    0x11, // ASMCL01 (CODE01)
    0x13, // TEXTCALL
    0x14, // TEXTJUMP
    0x15, // RET
    0x1c, // IFIO
    0x08, // EQUSTR
    0x19, // STIMM
    0x1a, // STMEM
    0x1b, // STBYTE
    0x40, // DIRECTCOM
    0x22, // PRINT
}};

// REPNE SCASB leaves CX=count-(index+1) and advances DI by index+1;
// a matching tag is dispatched at word index index*2. Unknown tags
// preserve the unmatched condition (ZF=0) and enter BBCLRUN_NONE.
constexpr std::optional<std::size_t> bbcTagIndex(std::uint8_t tag) noexcept {
    for (std::size_t i=0;i<kBbcTagDispatchTable.size();++i)
        if (kBbcTagDispatchTable[i]==tag) return i;
    return std::nullopt;
}
static_assert(bbcTagIndex(0x11U)==16U);
static_assert(bbcTagIndex(0x22U)==26U);
static_assert(!bbcTagIndex(0x00U));
} // namespace pm2::source98
