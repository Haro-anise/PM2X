#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <string_view>

namespace pm2 {

using PmGuestAddress = std::uint16_t;

enum class PmGuestLifetime {
    Global,
    LoadLocal,
};

// Canonical virtual beginning of KS2TBL.ASM's REG_TABLE. The original
// linked retail location is independently established in source_data_offsets.
inline constexpr PmGuestAddress kPc98VirtualRegisterTableAddress = 0x0100;
// KS2TBL: USERSTRING DW SSUSR; SSUSR DB 256 DUP(0),0,0.
// Retain the previously issued SSUSR virtual base; WORD is adjacent.
inline constexpr PmGuestAddress kPc98UserStringPointerWord = 0xa2fe;
inline constexpr PmGuestAddress kPc98UserStringAddress = 0xa300;
inline constexpr std::uint16_t kPc98UserStringCapacity = 258;
// PARAMETR.ASM: HLSTR reserves 28 bytes immediately before SCHED_SECTION.
inline constexpr PmGuestAddress kPc98HealthCareBufferAddress = 0x36e4;
inline constexpr std::uint16_t kPc98HealthCareBufferCapacity = 16;
inline constexpr std::uint16_t kPc98HealthCareStorage = 28;
inline constexpr PmGuestAddress kPc98SourceStringStackAddress = 0xb010;
inline constexpr std::uint16_t kPc98SourceStringStackCapacity = 0x0800;
// Fresh DATA reserves SSTK's two trailing bytes at B810..B811.
inline constexpr std::uint16_t kPc98SourceStringStackStorage = kPc98SourceStringStackCapacity + 2;
inline constexpr PmGuestAddress kPc98NullStringAddress = 0xb814;
inline constexpr PmGuestAddress kPc98DummyStringAddress = 0xb812;
// KS2TBL.ASM:803–809 control WORDs. Separate virtual cells preserve the
// stack base and legacy control WORD addresses (not retail adjacency).
inline constexpr PmGuestAddress kPc98StringStackCursorWord = 0xb818;
inline constexpr PmGuestAddress kPc98StringStackMaximumWord = 0xb81a;
inline constexpr PmGuestAddress kPc98StringStackBaseWord = 0xb81c;
inline constexpr PmGuestAddress kPc98NullStringPointerWord = 0xb81e;
inline constexpr PmGuestAddress kPc98FlagErrorWord = 0xb820;
// KS2TBL.ASM: STR_BUFF DB 255 DUP(' '),0,0. The address is
// a stable virtual DATA offset (not the unknown linked retail offset).
inline constexpr PmGuestAddress kPc98SharedStrBufferAddress = 0xbc20;
inline constexpr std::uint16_t kPc98SharedStrBufferCapacity = 257;
// KS2TBL.ASM: STR_VAL_BUFF DB 24 DUP(' '),0,0. Use a separate
// virtual slot: the historical STR_BUFF tail adjoins the already allocated
// CRTSKP region in this VM, so source physical adjacency is not modeled.
inline constexpr PmGuestAddress kPc98SharedStrValBufferAddress = 0xbd90;
inline constexpr std::uint16_t kPc98SharedStrValBufferCapacity = 26;
// MACLIB.ASM BUFFER: 18 initially zero bytes. Virtual DATA slot.
inline constexpr PmGuestAddress kPc98DecimalBufferAddress = 0xbdb0;
inline constexpr std::uint16_t kPc98DecimalBufferCapacity = 18;
// Virtual offset (NOT the original linked DATA relocation).  The 16 WORDs
// occupy persistent CODE01 DATA for PLTSET.ASM:CRTSKP.
inline constexpr PmGuestAddress kPc98PaletteSkipWordAddress = 0xbd30;
// Separate *virtual* slots for ASM-proven retail DATA aliases. Do not confuse
// them with the linked DS offsets defined in pc98_source_data_offsets.hpp.
// PLTEFC.ASM: OLCOLS, OLCOLE, STCOL, STPDEV, STPTIM, STPOFF, PROPRT.
inline constexpr PmGuestAddress kPc98PaletteEffectWordAddress = 0xbd60;
// BBCOMPIL.ASM: TEXTPSEG and TEXTPOFS (retail linked by pcrecomp crosscheck).
inline constexpr PmGuestAddress kPc98TextPointersWordAddress = 0xbd80;
inline constexpr PmGuestAddress kPc98UserAreaAddress = 0x6000;
inline constexpr std::uint16_t kPc98UserAreaCapacity = 700U * 2U;
// BBSYMBL.ASM declaration allocator DATA. TCHR offsets are relative to
// the virtual free-table start (separate original segments, not guest DS).
inline constexpr PmGuestAddress kPc98UserFreeAreaWord = 0xb822;
inline constexpr PmGuestAddress kPc98UserFreeOffsetWord = 0xb824;
inline constexpr PmGuestAddress kPc98UserFreeWordsWord = 0xb826;
inline constexpr PmGuestAddress kPc98UserRemainingWordsWord = 0xb828;
inline constexpr PmGuestAddress kPc98TchrSymbolSizeWord = 0xb82a;
inline constexpr PmGuestAddress kPc98TchrSymbolRemainingWord = 0xb82c;
inline constexpr PmGuestAddress kPc98TchrSymbolOffsetWord = 0xb82e;
inline constexpr PmGuestAddress kPc98TchrSymbolFreeOffsetWord = 0xb830;
inline constexpr PmGuestAddress kPc98TchrAddressMaxWord = 0xb832;
inline constexpr PmGuestAddress kPc98TchrAddressRemainingWord = 0xb834;
inline constexpr PmGuestAddress kPc98TchrAddressOffsetWord = 0xb836;
inline constexpr PmGuestAddress kPc98TchrAddressFreeOffsetWord = 0xb838;
// KS2TBL.ASM STRSYMLEN..DEFSSS, preserving their relative DATA layout.
// BBASYS.ASM private CMDWRD is separate from those public WORDs.
inline constexpr PmGuestAddress kPc98StrSymbolLengthWord = 0xb840;
inline constexpr PmGuestAddress kPc98StrSymbolMaximumWord = 0xb842;
inline constexpr PmGuestAddress kPc98StrSymbolPointerWord = 0xb844;
inline constexpr PmGuestAddress kPc98StrSymbolAddress = 0xb846;
inline constexpr PmGuestAddress kPc98DefSymbolLengthWord = 0xb868;
inline constexpr PmGuestAddress kPc98DefSymbolMaximumWord = 0xb86a;
inline constexpr PmGuestAddress kPc98DefSymbolPointerWord = 0xb86c;
inline constexpr PmGuestAddress kPc98DefSymbolAddress = 0xb86e;
inline constexpr PmGuestAddress kPc98CommandWordAddress = 0xb890;
inline constexpr std::uint16_t kPc98SymbolScratchCapacity = 34;
inline constexpr std::uint16_t kPc98CommandWordCapacity = 10;
// BBJUMP: virtual LBLBUFF aperture, preserving LABELADRS then LABELNAME.
// Offset WORDs are relative to this aperture, not real-mode segment addresses.
inline constexpr PmGuestAddress kPc98JumpBufferAddress = 0x7000;
inline constexpr std::uint16_t kPc98JumpAddressCapacity = 200;
inline constexpr std::uint16_t kPc98JumpLabelCapacity = 2048;
inline constexpr PmGuestAddress kPc98JumpAddressAddress = kPc98JumpBufferAddress;
inline constexpr PmGuestAddress kPc98JumpLabelAddress = kPc98JumpBufferAddress + 2 * kPc98JumpAddressCapacity;
inline constexpr PmGuestAddress kPc98JumpLabelSizeWord = 0xb89a;
inline constexpr PmGuestAddress kPc98JumpLabelLengthWord = 0xb89c;
inline constexpr PmGuestAddress kPc98JumpLabelOffsetWord = 0xb89e;
inline constexpr PmGuestAddress kPc98JumpAddressMaximumWord = 0xb8a0;
inline constexpr PmGuestAddress kPc98JumpAddressCountWord = 0xb8a2;
inline constexpr PmGuestAddress kPc98JumpAddressOffsetWord = 0xb8a4;
inline constexpr PmGuestAddress kPc98LabelPointerWord = 0xb8a6;
inline constexpr PmGuestAddress kPc98TextStartWord = 0xb8a8;
inline constexpr PmGuestAddress kPc98TextLengthWord = 0xb8aa;
// KS2TBL TEXTSTACK: 32 WORD storage; MXP=32 is a byte offset limit.
inline constexpr PmGuestAddress kPc98TextStackAddress = 0xb8ac;
inline constexpr PmGuestAddress kPc98TextStackMaximumWord = 0xb8ec;
inline constexpr PmGuestAddress kPc98TextStackCursorWord = 0xb8ee;
inline constexpr std::uint16_t kPc98TextStackStorageWords = 32;
// KS2TBL COMS/COMB each reserve COMP_LEN + 2. Virtual DATA only.
inline constexpr PmGuestAddress kPc98CompileSizeWord = 0xb8f0;
inline constexpr PmGuestAddress kPc98CompileSourceWord = 0xb8f2;
inline constexpr PmGuestAddress kPc98CompileBinaryWord = 0xb8f4;
inline constexpr PmGuestAddress kPc98CompileSourceCursorWord = 0xb8f6;
inline constexpr PmGuestAddress kPc98CompileBinaryCursorWord = 0xb8f8;
inline constexpr PmGuestAddress kPc98CompileNowTextWord = 0xb8fa;
inline constexpr PmGuestAddress kPc98CompileLineLengthWord = 0xb8fc;
inline constexpr PmGuestAddress kPc98CompileBinaryLengthWord = 0xb8fe;
inline constexpr PmGuestAddress kPc98CompileSourceAddress = 0xb900;
inline constexpr std::uint16_t kPc98CompileCapacity = 256;
inline constexpr std::uint16_t kPc98CompileStorage = kPc98CompileCapacity + 2;
inline constexpr PmGuestAddress kPc98CompileBinaryAddress = kPc98CompileSourceAddress + kPc98CompileStorage;

// Compiler lookup scratch follows the virtual COMB reservation.
inline constexpr PmGuestAddress kPc98SymbolOffsetWord = 0xbb04;
inline constexpr PmGuestAddress kPc98SymbolSegmentWord = 0xbb06;
inline constexpr PmGuestAddress kPc98SourceSymbolOffsetWord = 0xbb08;
inline constexpr PmGuestAddress kPc98SourceSymbolSegmentWord = 0xbb0a;
inline constexpr PmGuestAddress kPc98DimensionOffsetWord = 0xbb0c;
// This segment selector identifies the flat PM2X DATA aperture. It is
// independent of the segment value installed by a DOS MZ loader.
inline constexpr std::uint16_t kPc98VirtualDataSelector = 0;

inline constexpr std::uint16_t kPc98TchrSymbolCapacity = 1300;
inline constexpr std::uint16_t kPc98TchrAddressCapacity = 200;

// PC-98 PM-BASIC DATA is a 64 KiB byte address space. Symbol names resolve to
// little-endian WORD cells inside that image; guest pointers remain 16-bit
// addresses and never become host pointers.
class PmBasicGuestMemory {
public:
    static constexpr std::size_t kByteSize = 1U << 16U;

    std::uint8_t read8(PmGuestAddress address) const;
    void write8(PmGuestAddress address, std::uint8_t value);
    std::uint16_t read16(PmGuestAddress address) const;
    void write16(PmGuestAddress address, std::uint16_t value);

    PmGuestAddress resolveWord(std::string_view name,
                               std::uint16_t index = 0) const;
    bool containsSymbol(std::string_view name) const;
    void registerWords(std::string name, PmGuestAddress address,
                       std::uint16_t count, PmGuestLifetime lifetime);
    // Allows source code to index a declared array into a contiguous tail
    // occupied by another named array, while keeping the original declarations
    // and memory addresses intact.
    void registerWordsTailAlias(std::string_view name,
                                std::string_view tailAlias,
                                std::uint16_t tailAliasCount);
    void clearLoadLocalSymbols() noexcept;
    void registerCStringBuffer(PmGuestAddress address, std::uint16_t capacity);
    void registerCStringPointers(std::string_view name);
    bool containsCStringPointer(std::string_view name) const;
    std::string readCStringPointer(std::string_view name) const;
    void writeCStringPointer(std::string_view name, std::string_view value);

    std::string readCString(PmGuestAddress address) const;
    std::string readCString(PmGuestAddress address,
                            std::size_t maximumBytes) const;
    std::optional<PmGuestAddress> cStringBufferStart(PmGuestAddress address) const noexcept;
    bool containsCStringBuffer(PmGuestAddress address) const noexcept;
    std::string readCStringBuffer(PmGuestAddress address) const;
    void writeCStringBuffer(PmGuestAddress address, std::string_view value);
    void writeCString(PmGuestAddress address, std::string_view value);
    void writeCString(PmGuestAddress address, std::size_t capacity,
                      std::string_view value);


private:
    struct Symbol {
        PmGuestAddress address{};
        std::uint16_t count{};
        PmGuestLifetime lifetime{};
        bool cStringPointer{};
        std::string tailAlias;
        std::uint16_t tailAliasCount{};
    };

    static std::string normalize(std::string_view name);

    std::array<std::uint8_t, kByteSize> bytes_{};
    std::map<std::string, Symbol> symbols_;
    std::map<PmGuestAddress, std::uint16_t> cStringBuffers_;
};

// Registers the source-backed PC-98 common WORD blocks whose relative layout
// is established by PARAMETR.ASM and KS2TBL.ASM. Addresses are virtual DATA
// offsets; linked segment addresses are not available in the source bundle.
void registerPc98CounterAliases(PmBasicGuestMemory& memory);
void registerPc98DefaultTextTables(PmBasicGuestMemory& memory);
void registerPc98UserString(PmBasicGuestMemory& memory);
void registerPc98StringStackWords(PmBasicGuestMemory& memory);
void registerPc98DefinitionWords(PmBasicGuestMemory& memory);
void registerPc98ScannerWords(PmBasicGuestMemory& memory);
void registerPc98JumpWords(PmBasicGuestMemory& memory);
void registerPc98CompileWords(PmBasicGuestMemory& memory);
void resetPc98DefinitionWords(PmBasicGuestMemory& memory);
void registerPc98SharedStrValBuffer(PmBasicGuestMemory& memory);
void registerPc98CoreSourceGlobals(PmBasicGuestMemory& memory);

} // namespace pm2
