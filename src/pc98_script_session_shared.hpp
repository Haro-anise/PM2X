#pragma once
#include "pm2/pc98_script_session.hpp"
#include "pm2/pc98_asm_randam.hpp"
#include "pm2/pc98_asm_unitstr.hpp"
#include "pm2/pc98_asm_string_stack.hpp"
#include "pm2/pc98_asm_palette.hpp"
#include "pm2/pc98_asm_palette_tables.hpp"
#include "pm2/pc98_asm_palette_effects.hpp"
#include "pm2/pc98_asm_efc_dispatch.hpp"
#include "pm2/pc98_randam_semantics.hpp"
#include "pm2/pc98_palette_fixed_mix.hpp"
#include "pm2/pc98_code01_services.hpp"
#include "pm2/pc98_word_semantics.hpp"
#include "pm2/pc98_video_wid.hpp"
#include "pm2/pc98_video_musha.hpp"
#include "pm2/pc98_video_graph.hpp"
#include "pm2/pc98_icon88_data.hpp"
#include "pm2/pc98_indexed_surface.hpp"
#include "pm2/pc98_vtx_writer.hpp"
#include "pm2/pc98_layout.hpp"
#include "pm2/pc98_mini_font.hpp"
#include "pm2/pc98_resource_catalog.hpp"
#include "pm2/pc98_text.hpp"
#include "pm2/pc98_ending_editor.hpp"
#include "pm2/pc98_system_palette.hpp"
#include "pm2/pc98_palette.hpp"
#include "pm2/ending_vram_timing.hpp"
#include "pm2/new_game_setup.hpp"

#include "pm2/error.hpp"
#include "pm2/musha_contract.hpp"
#include "pm2/pmbasic_parser.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <cstdint>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <iterator>
#include <limits>
#include <span>
#include <sstream>
#include <stdexcept>
#include <string_view>
#include <system_error>
#include <utility>

// Private translation-unit helpers. No independent session state lives here.

namespace pm2 {
namespace {

constexpr std::array<std::int32_t, 200> kRetailRandomTable{
     7,130,123,118,196,166,138, 98, 83,157,186, 11, 24,146,197, 74,125, 25, 49,151,
    35,132,172, 63, 66, 67,152,183,176,173, 15, 23,167, 42, 47,158, 99,121, 78,101,
    71, 96, 84,122,144,115,100, 39,124, 72,  5,119,162,  8, 32, 85,171, 19,161,103,
   105,153,129,198, 75,199, 12,133,131,102, 43, 27, 80,154,200,149, 81,  2, 20,120,
   139, 36,178,  4,106,  1,108,126,  3,104,  6, 60,170,164, 73,  9, 18,190, 13,145,
    10, 28, 51, 14, 50,174,179, 38, 76,147, 16, 77,127, 79,128,163,134,175,165,140,
    90, 34,191,155, 70, 17,159,148, 88,107,135, 82,193, 59,168, 86, 21,192, 52, 22,
    68, 87, 69,188, 89, 91, 45, 92, 26, 29, 30,169,109,110, 31, 33, 53, 40, 37, 93,
   177, 41, 94, 44, 46, 56,141,111, 48,180,194, 95, 54,112,136, 55,181,116,182,137,
   113,150, 57,156,184, 58, 61, 62,187, 64, 65,185,189, 97,142,114,117,143,160,195,
};

constexpr std::array<std::pair<std::string_view, unsigned char>, 12>
    kKanjiCompactSmall{{
        {std::string_view{"\x83\x40", 2}, 0xa7U},
        {std::string_view{"\x83\x42", 2}, 0xa8U},
        {std::string_view{"\x83\x44", 2}, 0xa9U},
        {std::string_view{"\x83\x46", 2}, 0xaaU},
        {std::string_view{"\x83\x48", 2}, 0xabU},
        {std::string_view{"\x83\x83", 2}, 0xacU},
        {std::string_view{"\x83\x85", 2}, 0xadU},
        {std::string_view{"\x83\x87", 2}, 0xaeU},
        {std::string_view{"\x83\x62", 2}, 0xafU},
        {std::string_view{"\x81\x5b", 2}, 0xb0U},
        {std::string_view{"\x81\x7c", 2}, 0x2dU},
        {std::string_view{"\x81\x45", 2}, 0xa5U},
    }};

constexpr std::array<std::pair<std::string_view, unsigned char>, 46>
    kKanjiCompactLarge{{
        {std::string_view{"\x83\x41", 2}, 0xb1U},
        {std::string_view{"\x83\x43", 2}, 0xb2U},
        {std::string_view{"\x83\x45", 2}, 0xb3U},
        {std::string_view{"\x83\x47", 2}, 0xb4U},
        {std::string_view{"\x83\x49", 2}, 0xb5U},
        {std::string_view{"\x83\x4a", 2}, 0xb6U},
        {std::string_view{"\x83\x4c", 2}, 0xb7U},
        {std::string_view{"\x83\x4e", 2}, 0xb8U},
        {std::string_view{"\x83\x50", 2}, 0xb9U},
        {std::string_view{"\x83\x52", 2}, 0xbaU},
        {std::string_view{"\x83\x54", 2}, 0xbbU},
        {std::string_view{"\x83\x56", 2}, 0xbcU},
        {std::string_view{"\x83\x58", 2}, 0xbdU},
        {std::string_view{"\x83\x5a", 2}, 0xbeU},
        {std::string_view{"\x83\x5c", 2}, 0xbfU},
        {std::string_view{"\x83\x5e", 2}, 0xc0U},
        {std::string_view{"\x83\x60", 2}, 0xc1U},
        {std::string_view{"\x83\x63", 2}, 0xc2U},
        {std::string_view{"\x83\x65", 2}, 0xc3U},
        {std::string_view{"\x83\x67", 2}, 0xc4U},
        {std::string_view{"\x83\x69", 2}, 0xc5U},
        {std::string_view{"\x83\x6a", 2}, 0xc6U},
        {std::string_view{"\x83\x6b", 2}, 0xc7U},
        {std::string_view{"\x83\x6c", 2}, 0xc8U},
        {std::string_view{"\x83\x6d", 2}, 0xc9U},
        {std::string_view{"\x83\x6e", 2}, 0xcaU},
        {std::string_view{"\x83\x71", 2}, 0xcbU},
        {std::string_view{"\x83\x74", 2}, 0xccU},
        {std::string_view{"\x83\x77", 2}, 0xcdU},
        {std::string_view{"\x83\x7a", 2}, 0xceU},
        {std::string_view{"\x83\x7d", 2}, 0xcfU},
        {std::string_view{"\x83\x7e", 2}, 0xd0U},
        {std::string_view{"\x83\x80", 2}, 0xd1U},
        {std::string_view{"\x83\x81", 2}, 0xd2U},
        {std::string_view{"\x83\x82", 2}, 0xd3U},
        {std::string_view{"\x83\x84", 2}, 0xd4U},
        {std::string_view{"\x83\x86", 2}, 0xd5U},
        {std::string_view{"\x83\x88", 2}, 0xd6U},
        {std::string_view{"\x83\x89", 2}, 0xd7U},
        {std::string_view{"\x83\x8a", 2}, 0xd8U},
        {std::string_view{"\x83\x8b", 2}, 0xd9U},
        {std::string_view{"\x83\x8c", 2}, 0xdaU},
        {std::string_view{"\x83\x8d", 2}, 0xdbU},
        {std::string_view{"\x83\x8f", 2}, 0xdcU},
        {std::string_view{"\x83\x92", 2}, 0xa6U},
        {std::string_view{"\x83\x93", 2}, 0xddU},
    }};

std::size_t sourceStringLengthUntilSpace(std::string_view text) noexcept {
    const auto limit = std::min<std::size_t>(text.size(), 256U);
    for (std::size_t index = 0; index < limit; ++index) {
        if (static_cast<unsigned char>(text[index]) <= 0x20U) return index;
    }
    return limit;
}

template <std::size_t N>
std::string compactShiftJisKana(
    std::string_view text,
    const std::array<std::pair<std::string_view, unsigned char>, N>& table) {
    std::string result;
    result.reserve(text.size());
    for (std::size_t index = 0; index < text.size();) {
        const auto byte = static_cast<unsigned char>(text[index]);
        if (byte == 0U) break;
        const bool shiftJisLead =
            (byte >= 0x81U && byte <= 0x9fU) ||
            (byte >= 0xe0U && byte <= 0xfcU);
        if (!shiftJisLead || index + 1U >= text.size()) {
            result.push_back(text[index++]);
            continue;
        }
        const auto character = text.substr(index, 2U);
        const auto found = std::find_if(
            table.begin(), table.end(),
            [character](const auto& entry) { return entry.first == character; });
        if (found == table.end()) {
            result.append(character);
        } else {
            result.push_back(static_cast<char>(found->second));
        }
        index += 2U;
    }
    return result;
}

std::string kanjiTextCompact(std::string text, std::int32_t maxLength) {
    if (static_cast<std::int32_t>(sourceStringLengthUntilSpace(text)) <=
        maxLength) {
        return text;
    }
    // KANJITUME measures the entire string but both passes start at SI+2.
    if (text.size() < 2U) return text;
    text = text.substr(0, 2) + compactShiftJisKana(
        std::string_view(text).substr(2), kKanjiCompactSmall);
    if (static_cast<std::int32_t>(sourceStringLengthUntilSpace(text)) <=
        maxLength) {
        return text;
    }
    return text.substr(0, 2) + compactShiftJisKana(
        std::string_view(text).substr(2), kKanjiCompactLarge);
}

std::uint64_t nextPc98PaletteRevision(std::uint64_t current) {
    if (current == std::numeric_limits<std::uint64_t>::max()) {
        throw Error("PC-98 palette table revision counter exhausted");
    }
    return current + 1U;
}

void setPc98PaletteEntry(Pc98PaletteTable& table, std::size_t index,
                         Pc98Hsb source) {
    if (!table.active || !table.hasSourceHsb || index >= table.sourceHsb.size()) {
        return;
    }
    table.sourceHsb[index] = source;
    const auto mode = static_cast<int>(table.committedModes[index]);
    const auto hardware = pc98HardwareRgb4(
        source, static_cast<std::uint8_t>(index), mode);
    const auto host = pc98Rgb4ToHostRgb8(hardware);
    table.hardwareColors[index] = hardware;
    table.colors[index] = Pc98Rgb{host.red, host.green, host.blue};
    table.lcdRanks[index] =
        mode == static_cast<int>(Pc98HardwareMode::Bw)
            ? pc98LcdLevel(source) : 0U;
}

// C1SETCLR/C1PLPSET change the GDC's output registers. They may derive a
// direct register value from the selected palette table, but do not write
// that result back into the software work table.
void setPc98DisplayPaletteEntry(RetailPaletteState& palette,
                                const Pc98PaletteTable& basis,
                                std::size_t index, Pc98Hsb source) noexcept {
    auto& display = palette.committedDisplay;
    if (!display.active) display = basis;
    if (!display.active || !display.hasSourceHsb ||
        index >= display.sourceHsb.size()) {
        return;
    }
    setPc98PaletteEntry(display, index, source);
}

template<class Runtime>
Pc98Hsb priorClrRegisters(const Runtime& runtime) {
    return Pc98Hsb{
        static_cast<std::uint16_t>(runtime.variable("CLRVEW")),
        static_cast<std::uint16_t>(runtime.variable("CLRCNS")),
        static_cast<std::uint16_t>(runtime.variable("CLRBRI"))};
}

// PLTSET.ASM:C1PLSET -> PLSET8COL x2 -> C1SETCLR, on PC-98.
// Loading a software palette does NOT reset the 16 hardware DAC registers.
// This matters if PLTNUM repeats a color code: untouched DAC registers keep
// their old value. PHDP0..3 alias one shared PLTNUM physical array.
// The CPU CLR globals are not reset on a skipped C1PLSET slot. Use the
// actual previous registers instead of supplying the host default (0,0,0).
asm98::C1PaletteRegisters commitSourceC1PlSet(
    RetailPaletteState& palette, const Pc98PaletteTable& source,
    Pc98Hsb previousClr) {
    auto& display = palette.committedDisplay;
    if (!display.active) {
        display.committedModes = source.committedModes;
    }
    display.active = true;
    display.hasSourceHsb = true;
    display.record = source.record;
    display.resource = source.resource;
    const auto registers = asm98::c1plset(
        source.sourceHsb, palette.sourceCodeSlots, palette.sourceSkipWords,
        previousClr,
        [&](std::uint16_t code, Pc98Hsb hsb) {
            pc98WriteDirectDisplayColor(palette, code, hsb);
        });
    display.revision = nextPc98PaletteRevision(display.revision);
    // The source calls FAR_DKCMMD(0) at the end, which is an empty RET in
    // PLTSET.ASM. XXDKCMMD belongs to the calling PLTEFC routine, not here.
    return registers;
}

// OVLAP.ASM applies the low byte of MPAT to every PC-98 color plane. Its four
// rotating bytes describe the mask's scanline phase, not separate planes.
// `frameIndex` is the zero-based outer-major/inner-major pass (0..15).
void applyPc98OverlapFrame(const std::vector<std::uint8_t>& source,
                           int sourceWidth, int widthBytes, int height,
                           std::vector<std::uint8_t>& destination,
                           std::vector<std::uint8_t>& destinationAlpha,
                           int destinationWidth, int destinationX, int destinationY,
                           int frameIndex,
                           std::vector<std::uint8_t>* topPixels = nullptr,
                           std::vector<std::uint8_t>* topAlpha = nullptr) {
    if (frameIndex < 0 || frameIndex >= 16 || widthBytes <= 0 || height <= 0 ||
        sourceWidth != widthBytes * 8 ||
        source.size() != static_cast<std::size_t>(sourceWidth) * height ||
        destinationWidth <= 0 || destinationX < 0 || destinationY < 0 ||
        destinationX + sourceWidth > destinationWidth ||
        destination.size() % static_cast<std::size_t>(destinationWidth) != 0U ||
        destinationAlpha.size() != destination.size()) {
        throw Error("OVLAP frame surface geometry is invalid");
    }
    if ((topPixels == nullptr) != (topAlpha == nullptr) ||
        (topPixels != nullptr &&
         (topPixels->size() != destination.size() ||
          topAlpha->size() != destination.size()))) {
        throw Error("OVLAP top layer geometry is invalid");
    }
    const int destinationHeight = static_cast<int>(
        destination.size() / static_cast<std::size_t>(destinationWidth));
    if (destinationY + height > destinationHeight) {
        throw Error("OVLAP destination rectangle is outside the visible page");
    }

    const auto ror = [](std::uint8_t value) {
        return static_cast<std::uint8_t>((value >> 1U) | (value << 7U));
    };
    const auto shift = [](std::array<std::uint8_t, 4>& mask) {
        const auto first = mask[0];
        mask[0] = mask[1];
        mask[1] = mask[2];
        mask[2] = mask[3];
        mask[3] = first;
    };

    std::array<std::uint8_t, 4> frameMask{{0x88U, 0U, 0U, 0U}};
    for (int pass = 0; pass < frameIndex; ++pass) {
        shift(frameMask);
        if ((pass % 4) == 3) frameMask[0] = ror(frameMask[0]);
    }

    auto rowMask = frameMask;
    for (int row = 0; row < height; ++row) {
        const auto sourceRow = static_cast<std::size_t>(row) *
                               static_cast<std::size_t>(sourceWidth);
        const auto destinationRow =
            static_cast<std::size_t>(destinationY + row) *
                static_cast<std::size_t>(destinationWidth) +
            static_cast<std::size_t>(destinationX);
        const auto mask = rowMask[0];
        for (int x = 0; x < sourceWidth; ++x) {
            const auto bitMask = static_cast<std::uint8_t>(0x80U >> (x % 8));
            if ((mask & bitMask) == 0U) continue;
            const auto pixelIndex = destinationRow + static_cast<std::size_t>(x);
            auto& target = destination[pixelIndex];
            if (topAlpha != nullptr && (*topAlpha)[pixelIndex] != 0U) {
                target = static_cast<std::uint8_t>((*topPixels)[pixelIndex] & 0x0fU);
                (*topAlpha)[pixelIndex] = 0U;
            }
            target = static_cast<std::uint8_t>(
                source[sourceRow + static_cast<std::size_t>(x)] & 0x0fU);
            destinationAlpha[pixelIndex] = 255U;
        }
        shift(rowMask);
        for (auto& byte : rowMask) byte = ror(byte);
    }
}

constexpr std::array<std::string_view, 10> kSaveBaseNames{
    "B_TAIRYOKU", "B_KINRYOKU", "B_CHINOH", "B_KIHIN", "B_IROKE",
    "B_MORALS", "B_SHINKOH", "B_INGYO", "B_KANJUSEI", "B_STRESS",
};

constexpr std::array<std::string_view, 45> kSaveTechnicalNames{
    "H_SENSHI", "H_MAHO", "H_SYAKOH", "H_KAJI",
    "V_SENTOH", "V_KOUGEKI", "V_BOUGYO", "V_MAHOGIJUTSU",
    "V_MARYOKU", "V_KOHMARYOKU", "V_REIGI", "V_GEIJYUTSU",
    "V_WAJYUTU", "V_RYOURI", "V_SOUJISENTAKU", "V_KIDATE",
    "V_KOGK_KIN",
    "T_SENTOH", "T_KOUGEKI", "T_BOUGYO", "T_MAHOGIJUTSU",
    "T_MARYOKU", "T_KOHMARYOKU", "T_REIGI", "T_GEIJYUTSU",
    "T_WAJYUTU", "T_RYOURI", "T_SOUJISENTAKU", "T_KIDATE",
    "T_BK_SENTOH", "T_BK_KOUGEKI", "T_BK_BOUGYO", "T_BK_MAHOGIJUTSU",
    "T_BK_MARYOKU", "T_BK_KOHMARYOKU", "T_BK_REIGI", "T_BK_GEIJYUTSU",
    "T_BK_WAJYUTU", "T_BK_RYOURI", "T_BK_SOUJISENTAKU", "T_BK_KIDATE",
    "H_BK_SENSHI", "H_BK_MAHO", "H_BK_SYAKOH", "H_BK_KAJI",
};

constexpr std::array<std::string_view, 19> kSaveProfileNames{
    "P_BLOOD", "P_BLOOD[1]", "P_NENREI", "P_NENREI[1]",
    "P_BORTHDAY", "P_BORTHDAY[1]", "P_BORTHMONTH", "P_BORTHMONTH[1]",
    "P_BORTHYEAR", "P_BORTHYEAR[1]", "P_SHIKYU", "P_SHIKYU[1]",
    "P_SYUGOSEI", "P_SYUGOSEI[1]", "P_SHINCHO", "P_TAIJYU", "P_BUST",
    "P_WAIST", "P_HIP",
};

constexpr std::array<std::string_view, 5> kSaveBattleNames{
    "W_HP_MAX", "W_MP_MAX", "W_HP", "W_MP", "W_SENI",
};

constexpr std::array<std::string_view, 22> kSaveStatusNames{
    "S_BYOUKI", "S_HIKOUKA",
    "S_JINMYAKU[0]", "S_JINMYAKU[1]", "S_JINMYAKU[2]", "S_JINMYAKU[3]",
    "S_JINMYAKU[4]", "S_JINMYAKU[5]", "S_JINMYAKU[6]", "S_JINMYAKU[7]",
    "S_JINMYAKU[8]", "S_JINMYAKU[9]", "S_JINMYAKU[10]", "S_JINMYAKU[11]",
    "FLAG_BYOUKI", "FLAG_HIKOUKA", "FLAG_RENAI", "FLAG_KENKO",
    "GIRL_BODY", "GIRL_FACE", "GIRL_BREAST", "GIRL_DAMEG",
};

constexpr std::array<std::pair<std::string_view, std::size_t>, 12>
    kSaveCounterGroups{{
        {"RUN_OSHIRO", 10}, {"RUN_MACHI", 6}, {"RUN_TALK", 4},
        {"RUN_KENKOH", 5}, {"RUN_SYUGOSEI", 4}, {"RUN_KITAERU", 11},
        {"RUN_ARBEIT", 32}, {"GRA_ARBEIT", 16}, {"RUN_MUSYA", 5},
        {"RUN_BACANCE", 3}, {"RUN_SYUKAKUSAI", 5}, {"RUN_MONTH", 60},
    }};

constexpr std::array<std::string_view, 7> kSaveHiddenNames{
    "URA_BREAST_TYPE", "URA_HIP_TYPE", "URA_PRINCE", "URA_FATHER",
    "URA_STEWARD", "URA_MOTHER_LOVE", "URA_KILL_MONSTR",
};

constexpr std::array<std::string_view, 19> kSaveEventNames{
    "E_RIVAL", "E_KAISIN", "E_KEN", "E_COOL", "E_HOT", "E_COLX",
    "E_HOTX", "E_SEIREI", "E_UNICOON", "E_DEVIL", "E_BENUS", "E_CAT",
    "E_MERMAID", "E_PROPOSAL", "E_COOK_WIN", "E_EAT_EGG", "E_MAX_MP",
    "E_RWAY", "E_EV_SKIP",
};

constexpr std::array<std::string_view, 14> kSaveCalendarNames{
    "VAL_YEAR", "VAL_MONTH", "VAL_WEEK", "VAL_DAY", "VAL_A_DAY", "VAL_M_END",
    "TM_SEASON", "FLG_SHOGATSU", "FLG_URUBI", "FLG_CHRISTMAS_EVE",
    "FLG_G_BORTH", "FLG_M_BORTH", "FLG_HOLIDAY", "FLG_SYUKAKU",
};

std::uint16_t saveWord(std::span<const std::uint8_t> bytes,
                       std::size_t offset) {
    return static_cast<std::uint16_t>(bytes[offset]) |
           static_cast<std::uint16_t>(static_cast<std::uint16_t>(bytes[offset + 1U])
                                      << 8U);
}

std::uint32_t saveDword(std::span<const std::uint8_t> bytes,
                        std::size_t offset) {
    return static_cast<std::uint32_t>(saveWord(bytes, offset)) |
           (static_cast<std::uint32_t>(saveWord(bytes, offset + 2U)) << 16U);
}

void setSaveWord(std::vector<std::uint8_t>& bytes, std::size_t offset,
                 std::int32_t value) {
    const auto word = static_cast<std::uint16_t>(value);
    bytes[offset] = static_cast<std::uint8_t>(word & 0xffU);
    bytes[offset + 1U] = static_cast<std::uint8_t>(word >> 8U);
}

void setSaveDword(std::vector<std::uint8_t>& bytes, std::size_t offset,
                  std::int32_t value) {
    const auto dword = static_cast<std::uint32_t>(value);
    for (unsigned shift = 0; shift < 32; shift += 8) {
        bytes[offset + shift / 8U] =
            static_cast<std::uint8_t>((dword >> shift) & 0xffU);
    }
}

std::int32_t signedSaveWord(std::span<const std::uint8_t> bytes,
                            std::size_t offset) {
    return static_cast<std::int32_t>(
        static_cast<std::int16_t>(saveWord(bytes, offset)));
}

std::string indexedName(std::string_view base, std::size_t index) {
    return std::string(base) + '[' + std::to_string(index) + ']';
}

std::string fixedSaveString(std::span<const std::uint8_t> bytes,
                            std::size_t offset, std::size_t length) {
    const auto begin = bytes.begin() + static_cast<std::ptrdiff_t>(offset);
    const auto end = std::find(begin, begin + static_cast<std::ptrdiff_t>(length),
                               std::uint8_t{0});
    return std::string(begin, end);
}

void setFixedSaveString(std::vector<std::uint8_t>& bytes, std::size_t offset,
                        std::size_t length, std::string_view value) {
    // If the visible C string has not changed, retain the complete fixed
    // buffer byte-for-byte, including source padding/stale bytes.
    if (fixedSaveString(bytes, offset, length) == value) {
        return;
    }
    std::fill_n(bytes.begin() + static_cast<std::ptrdiff_t>(offset),
                static_cast<std::ptrdiff_t>(length), std::uint8_t{0});
    const auto count = std::min(length, value.size());
    std::copy_n(value.begin(), static_cast<std::ptrdiff_t>(count),
                bytes.begin() + static_cast<std::ptrdiff_t>(offset));
}

struct TextWindowDefault {
    std::int32_t x{};
    std::int32_t y{};
    std::int32_t width{};
    std::int32_t height{};
    std::int32_t facePosition{};
    std::int32_t columns{};
    std::int32_t rows{};
};

struct TextCursorDefault {
    std::int32_t xBytes{};
    std::int32_t yScanline{};
    std::int32_t lineStepScanlines{};
};

struct TextFaceDefault {
    std::int32_t xBytes{};
    std::int32_t y{};
    std::int32_t widthBytes{};
    std::int32_t height{};
    bool backup{};
};

// KOSO4/WIDTEXT.ASM WINDOW_STYLE_TABLE + TEXT_STYLE_TABLE.  Coordinates and
// widths stay in the original logical units (x/width are PC-98 byte columns;
// y/height are scan lines) for the compositor to translate later.
constexpr std::array<TextWindowDefault, 20> kTextWindowDefaults{{
    {},
    {4, 275, 39, 100, 0, 36, 4},
    {18, 160, 31, 120, 1, 28, 5},
    {31, 262, 31, 120, 2, 28, 5},
    {0, 400, 80, 80, 0, 77, 4},
    {44, 100, 31, 60, 0, 28, 2},
    {46, 192, 31, 144, 0, 28, 6},
    {4, 275, 28, 100, 0, 24, 4},
    {44, 290, 34, 100, 0, 32, 4},
    {31, 282, 17, 120, 2, 14, 4},
    {4, 275, 39, 100, 0, 36, 4},
    {31, 282, 31, 120, 2, 28, 5},
    {28, 284, 24, 98, 0, 22, 4},
    {18, 30, 31, 120, 1, 28, 5},
    {18, 160, 31, 120, 1, 28, 5},
    {31, 262, 31, 120, 2, 28, 5},
    {28, 240, 34, 128, 1, 26, 5},
    {28, 240, 34, 128, 2, 26, 5},
    {28, 240, 34, 128, 0, 26, 5},
    {28, 240, 45, 148, 0, 42, 6},
}};

// KOSO4/WIDTEXT.ASM source style-to-pattern-bank table. WIDTEXT WIDs
// sharing a bank replace its records on WIDAREA_BACK (C1PATCLR).
// WIDMULT owns bank 0.
constexpr std::array<std::int32_t, 20> kTextWindowPatternBanks{{
    -1, 1, 1, 2, -1, 3, 6, 1, 12, 7,
    8, 2, -1, 19, 20, 21, 11, 12, 8, 2,
}};

// KOSO4/WIDTEXT.ASM TEXT_STYLE_01..19 CHR_COLOR/BACK_COLOR fields.
// TXSLCT changes the style by window type; these are not scene-DAT colors.
constexpr std::array<std::int32_t, 20> kTextCharacterColors{{
    0, 15, 15, 15, 15, 15, 15, 15, 15, 15,
    15, 15, 0, 15, 15, 15, 0, 0, 0, 15,
}};
constexpr std::array<std::int32_t, 20> kTextBackgroundColors{{
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
    0, 0, 2, 0, 0, 0, 2, 2, 2, 0,
}};

// KOSO4/WIDTEXT.ASM DEF_WD*_XF/YF/XFL/YFL/F_BAK.  These are the values
// copied by WID_TEXT_OPEN before TXFACE calls WID_TEXT_FACE.  TXLC can then
// replace only the location/face-position fields; updateTextFacePosition()
// mirrors WID_TEXT_LOCATE's formulas for that mutable case.
constexpr std::array<TextFaceDefault, 20> kTextFaceDefaults{{
    {},
    {39, 275, 14, 120, false},
    {4, 168, 14, 120, true},
    {64, 270, 14, 120, true},
    {0, 400, 0, 0, false},
    {1, 1, 1, 1, false},
    {1, 1, 1, 1, false},
    {39, 275, 14, 120, false},
    {1, 1, 14, 120, false},
    {50, 290, 14, 120, true},
    {39, 275, 14, 120, false},
    {64, 270, 14, 156, true},
    {0, 0, 0, 0, false},
    {4, 38, 14, 120, true},
    {4, 168, 14, 120, true},
    {64, 270, 14, 120, true},
    {14, 252, 16, 140, true},
    {63, 252, 16, 140, true},
    {1, 1, 10, 10, false},
    {1, 1, 10, 10, false},
}};

// KOSO4/WIDTEXT.ASM TEXT_STYLE_01..19 initial cursor coordinates and
// vertical steps. WID_TEXT_LOCATE applies a separate, documented dynamic
// offset when a script calls TXLC.
TextCursorDefault textCursorDefault(std::int32_t type,
                                    const TextWindowDefault& window) {
    if (type == 4)
        return {kPc98DebugTextDefaultXBytes,
                kPc98DebugTextDefaultYScanlines,
                kPc98DebugTextLineStepScanlines};
    if (type == 12)
        return {window.x,
                window.y + kPc98DefaultText12YOffsetScanlines,
                kPc98StandardTextLineStepScanlines};
    if (type >= 16 && type <= 18)
        return {window.x + kPc98ProfileTextXOffsetBytes,
                window.y + kPc98ProfileTextYOffsetScanlines,
                kPc98StandardTextLineStepScanlines};
    if (type == 19)
        return {window.x + kPc98DefaultText19XOffsetBytes,
                window.y + kPc98LocatedTextYOffsetScanlines,
                kPc98StandardTextLineStepScanlines};
    return {window.x + kPc98LocatedTextXOffsetBytes,
            window.y + kPc98LocatedTextYOffsetScanlines,
            kPc98StandardTextLineStepScanlines};
}

std::string textKey(std::string_view field, std::int32_t type) {
    return "PM2_TX_" + std::string(field) + '[' + std::to_string(type) + ']';
}

std::string graphKey(std::string_view field, std::int32_t handle,
                     std::int32_t record = -1) {
    auto result = "PM2_GRAPH_" + std::string(field) + '[' +
                  std::to_string(handle) + ']';
    if (record >= 0) {
        result += '[' + std::to_string(record) + ']';
    }
    return result;
}

std::string graphNameKey(std::string_view field, std::int32_t index) {
    return "PM2_GR_NAME_" + std::string(field) + '[' +
           std::to_string(index) + ']';
}

bool validTextWindow(std::int32_t type) {
    return type >= 1 && type < static_cast<std::int32_t>(kTextWindowDefaults.size());
}

const TextFaceDefault& textFaceDefault(std::int32_t type) {
    if (!validTextWindow(type)) {
        throw Error("text output has no valid current window");
    }
    return kTextFaceDefaults[static_cast<std::size_t>(type)];
}

std::string fixedTwoDecimal(std::int32_t value) {
    const auto wide = static_cast<std::int64_t>(value);
    const auto magnitude = wide < 0 ? -wide : wide;
    auto result = (wide < 0 ? std::string("-") : std::string{}) +
                  std::to_string(magnitude / 100) + '.';
    const auto fraction = magnitude % 100;
    if (fraction < 10) {
        result.push_back('0');
    }
    result += std::to_string(fraction);
    return result;
}

std::string fixedWidthDecimal(std::int32_t value, std::size_t width) {
    auto result = std::to_string(value);
    if (result.size() < width) {
        result.insert(result.begin(), width - result.size(), ' ');
    }
    return result;
}

std::string variableSourceInteger(std::int32_t value) {
    // BBCTOOL.ASM dispatches EDTX(8) to BBTX2VSTR, which uses c_SIGSTR and
    // promotes a one-digit value to a full-width numeral. EDTX(7) is the
    // separate fixed-width field and deliberately remains half-width.
    if (value >= 0 && value <= 9) {
        return {static_cast<char>(0x82),
                static_cast<char>(0x4f + value)};
    }
    return std::to_string(value);
}

// KOSO10/MAINLP.ASM maps ending scratch directly onto source ARA allocations.
// The readable indexed raster is transient; only packed one-plane bytes live
// in the aliased RAM and the video checkpoint stores that allocation once.
constexpr int kEndingStaffWidth = 320;
constexpr std::array<int, 3> kEndingStaffHeights{1630, 1290, 1630};

// KOSO10 MAINLP ENDTEXT3N/ENDTEXT3GET: BX=2/3 selects ARA007/008;
// every other WORD selects ARA006.
constexpr int endingStaffPage(std::int32_t value) noexcept {
    const auto word = static_cast<std::uint16_t>(value);
    return word == 2U ? 2 : word == 3U ? 3 : 1;
}
static_assert(endingStaffPage(0) == 1 && endingStaffPage(-1) == 1 &&
              endingStaffPage(2) == 2 && endingStaffPage(3) == 3 &&
              endingStaffPage(0x10002) == 2);


constexpr int kEndingTextRasterWidth = 480; // ARA005 width 60 PC-98 bytes.
constexpr int kEndingTextRasterHeight = 1000; // KOSO10/MAINLP ENDTEXT2N.

std::string endingPageValidKey(int page) {
    if (page < 5 || page > 8) {
        throw Error("ENDING.COM source page ID must be 5..8");
    }
    return "PM2_ENDING_ARA_PAGE_VALID_" + std::to_string(page);
}

VideoRamView endingPageView(Pc98VideoState& video, int page) {
    switch (page) {
    case 5: return video.araPlaneView(Pc98Ara::Ara005, 0);
    case 6: return video.araPlaneView(Pc98Ara::Ara006, 0);
    case 7: return video.araPlaneView(Pc98Ara::Ara007, 0);
    case 8: return video.araPlaneView(Pc98Ara::Ara008, 0);
    default: throw Error("ENDING.COM source page ID must be 5..8");
    }
}

void storeEndingMonochromeRaster(VideoRamView destination,
                                 std::string_view indexed,
                                 int widthPixels, int height) {
    if (widthPixels <= 0 || (widthPixels & 7) != 0 || height <= 0 ||
        indexed.size() != static_cast<std::size_t>(widthPixels) *
                              static_cast<std::size_t>(height) ||
        static_cast<std::uint32_t>(widthPixels / 8) >
            destination.strideBytes()) {
        throw Error("ENDING.COM monochrome raster geometry is invalid");
    }
    for (int y = 0; y < height; ++y) {
        for (int byteX = 0; byteX < widthPixels / 8; ++byteX) {
            std::uint8_t packed = 0U;
            for (int bit = 0; bit < 8; ++bit) {
                const auto pixel = static_cast<std::uint8_t>(indexed[
                    static_cast<std::size_t>(y) * widthPixels + byteX * 8 + bit]);
                if (pixel != 0U && pixel != 15U) {
                    throw Error("ENDING.COM raster contains a non-monochrome pixel");
                }
                if (pixel == 15U) {
                    packed = static_cast<std::uint8_t>(
                        packed | static_cast<std::uint8_t>(0x80U >> bit));
                }
            }
            destination.write(static_cast<std::uint32_t>(byteX),
                              static_cast<std::uint32_t>(y), packed);
        }
    }
}

std::uint8_t endingMonochromePixel(const VideoRamView& source, int x, int y) {
    if (x < 0 || y < 0) throw Error("ENDING.COM pixel is outside source RAM");
    const auto packed = source.read(static_cast<std::uint32_t>(x / 8),
                                    static_cast<std::uint32_t>(y));
    return (packed & static_cast<std::uint8_t>(0x80U >> (x & 7))) != 0U
        ? 15U : 0U;
}

std::uint8_t endingRedPlanePixel(std::uint8_t destination,
                                 std::uint8_t monochrome) {
    // MAINLP GET_VRAM_SEGMENT(ARAVRM,1) -> MOV1VR writes the red
    // plane only. The other three destination planes remain in place.
    return static_cast<std::uint8_t>((destination & 0x0dU) | (monochrome & 2U));
}

int endingVramImageScore(const VideoRamView& source, int startXByte,
                         int startY) {
    if (startXByte < 0 || startXByte + 1 >= 60 || startY < 0) {
        throw Error("VRM_IMAGE_CHK 16x2-byte source exceeds ARA005");
    }
    int score = 0;
    for (int row = 0; row < 16; ++row) {
        for (int column = 0; column < 2; ++column) {
            const auto byte = source.read(
                static_cast<std::uint32_t>(startXByte + column),
                static_cast<std::uint32_t>(startY + row));
            if (byte != 0xffU) score += byte == 0U ? 3 : 1;
        }
    }
    return score;
}

Pc98IndexedSurface indexedAraSurface(const Pc98VideoState& video, Pc98Ara ara) {
    std::uint32_t widthBytes = 0;
    std::uint32_t height = 0;
    switch (ara) {
    case Pc98Ara::Ara001: widthBytes = 40U; height = 400U; break;
    case Pc98Ara::Ara002: widthBytes = 42U; height = 384U; break;
    case Pc98Ara::Ara003: widthBytes = 60U; height = 268U; break;
    case Pc98Ara::Ara004: widthBytes = 56U; height = 288U; break;
    default:
        throw Error("PC-98 indexed adapter requires a four-plane ARA view");
    }
    return Pc98IndexedSurface(
        "ARA00" + std::to_string(static_cast<unsigned>(ara)), widthBytes * 8U,
        height, video.araPlaneViews(ara));
}

Pc98Ara animeAra(int windowType) {
    if (windowType < 0 || windowType > 2) {
        throw Error("WWANIME window type is outside 0..2");
    }
    return windowType == 0 ? Pc98Ara::Ara002 : Pc98Ara::Ara003;
}

Pc98IndexedSurface animeIndexedAraSurface(const Pc98VideoState& video,
                                          int windowType) {
    return indexedAraSurface(video, animeAra(windowType));
}

struct AnimeWorkGeometry {
    int baseXBytes{};
    int baseY{};
    int widthBytes{};
    int height{};
};

AnimeWorkGeometry animeWorkGeometry(int windowType) {
    switch (windowType) {
    case 0: return {0, 0, 40, 128};
    case 1: return {0, 0, 54, 180};
    case 2: return {0, 30, 54, 180};
    default: throw Error("WWANIME window type is outside 0..2");
    }
}

// WWANIME keeps its public DTO in a 640x400 compatibility layout, but the
// source work page is the active ARA002/ARA003 view into VVVRAM. Hydrate only
// while a command is running, flush to the shared source bytes, then discard
// the duplicate indexed raster at the command boundary.
class IndexedAnimeAraRasterCache {
public:
    IndexedAnimeAraRasterCache(const Pc98VideoState& video,
                               RetailAnimeState& anime)
        : anime_(anime), surface_(animeIndexedAraSurface(video, anime.windowType)) {
        constexpr auto kPixels = 640U * 400U;
        if (anime_.workingPixels.size() != kPixels) {
            anime_.workingPixels.assign(kPixels, 0U);
        } else {
            std::fill(anime_.workingPixels.begin(), anime_.workingPixels.end(), 0U);
        }
        if (anime_.workingAlpha.size() != kPixels) {
            anime_.workingAlpha.assign(kPixels, 0U);
        }
        const auto source = surface_.pixels();
        for (std::uint32_t y = 0; y < surface_.height(); ++y) {
            std::copy_n(source.begin() + static_cast<std::ptrdiff_t>(
                            static_cast<std::size_t>(y) * surface_.width()),
                        surface_.width(),
                        anime_.workingPixels.begin() + static_cast<std::ptrdiff_t>(
                            static_cast<std::size_t>(y) * 640U));
        }
    }

    IndexedAnimeAraRasterCache(const IndexedAnimeAraRasterCache&) = delete;
    IndexedAnimeAraRasterCache& operator=(const IndexedAnimeAraRasterCache&) = delete;

    void refreshWorkingPixels() {
        constexpr std::uint32_t kCompatibilityStride = 640U;
        if (anime_.workingPixels.size() != 640U * 400U) {
            anime_.workingPixels.assign(640U * 400U, 0U);
        } else {
            std::fill(anime_.workingPixels.begin(), anime_.workingPixels.end(), 0U);
        }
        const auto source = surface_.pixels();
        for (std::uint32_t y = 0; y < surface_.height(); ++y) {
            std::copy_n(source.begin() + static_cast<std::ptrdiff_t>(
                            static_cast<std::size_t>(y) * surface_.width()),
                        surface_.width(),
                        anime_.workingPixels.begin() + static_cast<std::ptrdiff_t>(
                            static_cast<std::size_t>(y) * kCompatibilityStride));
        }
    }

    ~IndexedAnimeAraRasterCache() noexcept {
        try {
            constexpr std::uint32_t kCompatibilityStride = 640U;
            if (anime_.workingPixels.size() == 640U * 400U) {
                surface_.replaceFromRowMajor(anime_.workingPixels,
                                             kCompatibilityStride);
            }
        } catch (...) {
            // The cache geometry and four-bit colors are validated by its
            // adapter; cleanup must not mask the source command result.
        }
        anime_.workingPixels.clear();
    }

private:
    RetailAnimeState& anime_;
    Pc98IndexedSurface surface_;
};

// Several older command implementations use a row-major indexed buffer while
// they are executing. Treat that buffer as a short-lived adapter cache: ARA
// bytes are read on entry, every write is flushed before leaving the command,
// and the compatibility vector is empty at stable command/checkpoint edges.
class IndexedAraRasterCache {
public:
    IndexedAraRasterCache(Pc98VideoState& video, RetailBackgroundState& state,
                          Pc98Ara ara)
        : state_(state), surface_(indexedAraSurface(video, ara)) {
        if (state_.width != static_cast<int>(surface_.width()) ||
            state_.height != static_cast<int>(surface_.height()) ||
            state_.alpha.size() !=
                static_cast<std::size_t>(surface_.width()) * surface_.height()) {
            throw Error("PC-98 ARA raster cache metadata does not match its view");
        }
        state_.indexedPixels = surface_.pixels();
    }

    IndexedAraRasterCache(const IndexedAraRasterCache&) = delete;
    IndexedAraRasterCache& operator=(const IndexedAraRasterCache&) = delete;

    ~IndexedAraRasterCache() noexcept {
        try {
            if (state_.indexedPixels.size() ==
                static_cast<std::size_t>(surface_.width()) * surface_.height()) {
                surface_.replaceFromRowMajor(state_.indexedPixels,
                                             surface_.width());
            }
        } catch (...) {
            // Bounds and color values were validated at construction and by
            // the command's existing writes; cleanup must not mask its result.
        }
        state_.indexedPixels.clear();
    }

private:
    RetailBackgroundState& state_;
    Pc98IndexedSurface surface_;
};

void rasterizeEndingTextMonochrome(
    VideoRamView destination, std::string_view text, int rasterWidth,
    int pageHeight, int lineHeight, const Pc98GlyphAtlas* hostAtlas,
    int startXBytes, int startY, bool allowTrailingEditorByte) {
    if (lineHeight < 1 || lineHeight > 64) {
        throw Error("ENDING.COM text line height outside 1..64");
    }
    if (rasterWidth < 16 || rasterWidth > 640 || pageHeight < 16 ||
        pageHeight > 1630 || (rasterWidth & 7) != 0) {
        throw Error("ENDING.COM invalid offscreen text raster dimensions");
    }
    Pc98GlyphAtlas fallbackAtlas;
    std::string error;
    if (hostAtlas == nullptr) {
        std::filesystem::path font = "resources/pc98/FONT.BMP";
        if (const char* env = std::getenv("PM2X_PC98_FONT"); env && *env)
            font = env;
        if (!loadPc98JpnFontBmpFile(font.string(), fallbackAtlas, error))
            throw Error("ENDING.COM staff raster: " + error);
        hostAtlas = &fallbackAtlas;
    }
    const Pc98VtxWriteStyle style{
        0, 0U, Pc98VtxWriteMode::Or, true};
    const auto result = Pc98VtxWriter::rasterizeMonochromeLine(
        destination, rasterWidth, pageHeight, *hostAtlas, text,
        startXBytes, startY, style, allowTrailingEditorByte,
        lineHeight, true);
    if (!result.success) {
        throw Error("ENDING.COM staff raster: " + result.diagnostic);
    }
}

std::string normalized(std::string value) {
    return LbxArchive::normalizeName(std::move(value));
}

template <std::size_t N>
bool oneOf(std::string_view value,
          const std::string_view (&candidates)[N]) noexcept {
    return std::find(std::begin(candidates), std::end(candidates), value) !=
           std::end(candidates);
}

bool isPc98GraphicsNativeName(std::string_view name) noexcept {
    static constexpr std::string_view names[]{
        "GR_OPEN", "GRPOPEN", "GRPUPD", "GR_CLOSE", "GRPCLS", "GR_F",
        "PROFILE", "PROPROPEN", "PROPRUPD", "STATUS", "PROLONG", "PRICON",
        "GOLDOPEN", "GOLDUPD", "WWFRAME", "WWPROF", "WWGIRL", "WWTOUR",
        "WWIVENT", "WWANIME", "TXLC", "TXTSZ", "TXSLCT", "TXSYU", "TXOPEN",
        "TXCLOSE", "TXFACE", "TXGIRL", "TXGIRK", "TXF", "TXT", "TXA", "TXJP",
        "TXPOINT", "TXGOLD", "TXS2KETA", "TXCLR", "TXLF", "TXPAUSE", "EDTX",
        "__PM2_VISUAL_TEXT", "__PM2_RAW_VISUAL", "P98F", "PARC", "PTBK", "PTMD", "PTLD", "PTLA",
        "PTCLR", "PTX", "PTM", "PTF", "PTMF", "PTMFX", "PTGT",
        "C1PATTPD", "PTPLT",
        "PALET_SETONLY", "PALET_SET", "GG_LINE", "PIC", "EFC", "SCHD_OPEN",
        "SCHD_CLOSE", "SCHD_ICON", "ITEMPRN",
    };
    return oneOf(name, names);
}

bool isWaitFenceNativeName(std::string_view name) noexcept {
    static constexpr std::string_view names[]{
        "WAIT1", "WAIT2", "WAITU", "__PM2_TEXT_TIMER", "SLCT", "SLCTX",
        "ITEMSLCT", "ITEMST",
        "NAMEIN", "WWMUSYA",
    };
    return oneOf(name, names);
}

bool isPatternBankNativeName(std::string_view name) noexcept {
    static constexpr std::string_view names[]{
        "PTBK", "PTMD", "PTLD", "PTLA", "PTCLR", "PTX", "PTM", "PTF",
        "PTMF", "PTMFX", "PTGT", "C1PATTPD",
    };
    return oneOf(name, names);
}

bool isPatternSurfaceNativeName(std::string_view name) noexcept {
    static constexpr std::string_view names[]{
        "PTX", "PTM", "PTF", "PTMF", "PTMFX", "PTGT",
    };
    return oneOf(name, names);
}

bool validPatternBank(std::int32_t bank) {
    // KS2TBL.ASM exposes 25 built-in banks (#0..#24).  PATTAN.ASM exposes
    // three compiled-in banks addressed as 100..102 by BNKNUM.
    return (bank >= 0 && bank < 25) || (bank >= 100 && bank < 103);
}

std::int32_t monthDays(std::int32_t year, std::int32_t month) {
    // Reuse the source WIDCLEND URUU_CHK implementation already used by NAMEIN.
    // Its century boundary test uses year-1, unlike Gregorian calendars.
    return newGameSetupMonthDays(year, month);
}

std::int32_t dayOfYear(std::int32_t year, std::int32_t month,
                       std::int32_t day) {
    auto result = day;
    for (std::int32_t current = 1; current < month; ++current) {
        // monthDays already returns 29 for February in a leap year. The
        // source ALL_DAY routine adds one leap day to its common-year month
        // table; adding a second correction here shifted every later date's
        // weekday and season ordinal by one.
        result += monthDays(year, current);
    }
    return result;
}

std::int32_t ageAt(std::int32_t year, std::int32_t month,
                   std::int32_t day, std::int32_t birthYear,
                   std::int32_t birthMonth, std::int32_t birthDay) {
    // YOURAGE compares words with unsigned jumps (JNB/JB/JNBE).
    const auto currentYear = static_cast<std::uint16_t>(year);
    const auto currentMonth = static_cast<std::uint16_t>(month);
    const auto currentDay = static_cast<std::uint16_t>(day);
    const auto bornYear = static_cast<std::uint16_t>(birthYear);
    const auto bornMonth = static_cast<std::uint16_t>(birthMonth);
    const auto bornDay = static_cast<std::uint16_t>(birthDay);
    if (bornYear >= currentYear) return 0;
    const auto hadBirthday = currentMonth > bornMonth ||
                             (currentMonth == bornMonth && currentDay >= bornDay);
    return pc98SignedWordProjection(static_cast<std::uint16_t>(
        currentYear - bornYear - 1 + (hadBirthday ? 1 : 0)));
}

std::int32_t weekday(std::int32_t year, std::int32_t month,
                     std::int32_t day) {
    // This is the same Gregorian leap-day count used by the authoritative
    // WIDCLEND.ASM WEEK_CHK routine: Sunday=0 ... Saturday=6.
    const auto previousYear = year - 1;
    const auto leapDays = previousYear / 4 - previousYear / 100 +
                          previousYear / 400;
    return (leapDays + year - 1 + dayOfYear(year, month, day)) % 7;
}

std::int32_t specialCalendarDay(const PmBasicAbiState& state,
                                std::int32_t month,
                                std::int32_t day) {
    const auto age = state.readVariable ? state.readVariable("P_NENREI") : 0;
    const auto birthMonth = state.readVariable ? state.readVariable("P_BORTHMONTH") : 0;
    const auto birthDay = state.readVariable ? state.readVariable("P_BORTHDAY") : 0;
    if (age == 10 && month == birthMonth && day == birthDay) {
        return 1;
    }
    if (age >= 18) {
        return 2;
    }
    if (age >= 17 && birthMonth > 0) {
        auto previousMonth = birthMonth - 1;
        for (int special = 3; special <= 6; ++special) {
            if (previousMonth == 0) {
                previousMonth = 12;
            }
            if (month == previousMonth) {
                return special;
            }
            --previousMonth;
        }
    }
    return 0;
}

void appendScript(PmScript& destination, const PmScript& source) {
    const auto base = destination.statements.size();
    destination.statements.insert(destination.statements.end(),
                                  source.statements.begin(), source.statements.end());
    for (const auto& [label, position] : source.labels) {
        if (!destination.labels.emplace(label, base + position).second) {
            destination.diagnostics.push_back(
                {PmSourceLocation{destination.name, 1, 1},
                 "duplicate label while merging comma-loaded script: " + label});
        }
    }
    destination.diagnostics.insert(destination.diagnostics.end(),
                                   source.diagnostics.begin(), source.diagnostics.end());
}


std::vector<std::string> splitProgramName(const std::string& value) {
    std::vector<std::string> result;
    std::size_t begin = 0;
    while (begin <= value.size()) {
        const auto separator = value.find('+', begin);
        const auto part = value.substr(begin, separator - begin);
        if (!part.empty()) {
            result.push_back(part);
        }
        if (separator == std::string::npos) {
            break;
        }
        begin = separator + 1U;
    }
    return result;
}

static int mushaDirectionSelectionForInput(const MushaInputFrame& input) {
    if (input.back) return 5; // WIDDIRSL camp (the shell maps Back to camp).
    const int dx = static_cast<int>(input.right) - static_cast<int>(input.left);
    const int dy = static_cast<int>(input.down) - static_cast<int>(input.up);
    if (dx == -1 && dy == -1) return 6;
    if (dx == 1 && dy == -1) return 7;
    if (dx == -1 && dy == 1) return 8;
    if (dx == 1 && dy == 1) return 9;
    if (dy == -1) return 1;
    if (dy == 1) return 2;
    if (dx == -1) return 3;
    if (dx == 1) return 4;
    return 0;
}

static std::array<bool, 5> mushaDirectionPressedRecords(int selected) {
    std::array<bool, 5> pressed{};
    switch (selected) {
    case 1: case 2: case 3: case 4: case 5:
        pressed[static_cast<std::size_t>(selected - 1)] = true;
        break;
    case 6: pressed[0] = pressed[2] = true; break;
    case 7: pressed[0] = pressed[3] = true; break;
    case 8: pressed[1] = pressed[2] = true; break;
    case 9: pressed[1] = pressed[3] = true; break;
    default: break;
    }
    return pressed;
}

} // namespace (session internal helpers)
} // namespace pm2
