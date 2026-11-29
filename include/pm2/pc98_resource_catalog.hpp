#pragma once

#include "pm2/pt1.hpp"
#include "pm2/pc98_palette.hpp"

#include <array>
#include <cstdint>
#include <map>
#include <optional>
#include <span>
#include <string_view>
#include <string>
#include <vector>

namespace pm2 {

class ResourceProvider;

struct Pc98Rgb {
    std::uint8_t r{};
    std::uint8_t g{};
    std::uint8_t b{};
    bool operator==(const Pc98Rgb&) const = default;
};

struct Pc98PaletteTable {
    bool active{};
    int record{-1};
    std::string resource;
    std::array<Pc98Rgb, 16> colors{};
    Pc98HsbPalette sourceHsb{};
    bool hasSourceHsb{};
    // Keep the source-facing four-bit register code and the display mode for
    // each entry alongside its host RGB result. BW ranks are not RGB bits.
    Pc98Rgb4Palette hardwareColors{};
    std::array<std::uint8_t, 16> lcdRanks{};
    std::array<Pc98HardwareMode, 16> committedModes{};
    std::uint64_t revision{};
};

// PTPLT installs one source PT1 binary record in a PC-98 palette table.
// Keep all eight targets because PTPLT is script-owned state.
struct RetailPaletteState {
    std::array<Pc98PaletteTable, 8> tables{};
    // PTPLT's current external PT1 records. PALET_SET/PALET_SETONLY select a
    // record loaded here when present, otherwise from resident bank 101.
    std::array<Pc98PaletteTable, 16> records{};
    // PLTTBL.ASM PHDP0L/PHDP1L/PHDP2L/PHDP3L are aliases to the
    // same PALET WORD array (likewise the H halves). PLTNUM is therefore
    // shared across all C1PLGET/PUT/SET tables, not stored per table.
    // sourceHsb values remain at the ORIGINAL physical PALET slot address;
    // this array selects which hardware DAC code each slot writes.
    std::array<std::uint16_t, 16> sourceCodeSlots{
        {0, 9, 10, 11, 12, 13, 14, 15, 8, 1, 2, 3, 4, 5, 6, 7}};
    // PLTSET.ASM:CRTSKP is 16 WORDs in CODE01 DATA, indexed by software
    // DAC code. Only the exact WORD value 1 suppresses C1SETCLR. In the
    // shipped ASM all entries start at zero; no regular writer was found.
    // Preserve the guest global as state instead of fabricating zero masks at
    // each C1PLSET/C1PLPSET call. This is not yet a mapped 8086 DS address.
    std::array<std::uint16_t, 16> sourceSkipWords{};
    int selectedTarget{};
    // Actual PC-98 analog/LCD output registers. NORMIN writes the selected
    // staging table; PIC(19) writes one register directly. PTPLT,
    // PALET_SETONLY, and PIC(20) edit staging tables without changing output.
    Pc98PaletteTable committedDisplay{};
    int selectedRecord{-1};
    std::string lastResource;
    std::string catalogResource;
};

class Pc98ResourceCatalog {
public:
    // Retail attr4 is six blocks of eight little-endian H/S/V u16 values.
    // This existing RGB8 view applies source-derived normal-analog RGB4
    // conversion then the explicit nibble*17 host normalization policy.
    // Other SW_ANALOG hardware modes remain unsupported here.
    static bool decodePalette(std::string resource, int record, int target,
                              const Pt1Part& part, Pc98PaletteTable& table,
                              std::string& error);
};

enum class Pc98ItemIconReferenceKind {
    None,
    Invalid,
    Part,
};

struct Pc98ItemIconReference {
    Pc98ItemIconReferenceKind kind{Pc98ItemIconReferenceKind::None};
    int icon{};
    std::string resource;
    std::size_t partIndex{};
};

Pc98ItemIconReference resolvePc98ItemIcon(int icon);

enum class Pc98ItemIconLookupStatus {
    NoIcon,
    InvalidId,
    Available,
    ResourceUnavailable,
    PartUnavailable,
};

struct Pc98ItemIconImage {
    int width{};
    int height{};
    std::vector<std::uint8_t> indexedPixels;
    std::vector<std::uint8_t> alpha;
};

struct Pc98ItemIconLookup {
    Pc98ItemIconLookupStatus status{Pc98ItemIconLookupStatus::NoIcon};
    Pc98ItemIconReference reference;
    const Pc98ItemIconImage* image{};
    std::string diagnostic;
};

// The native catalog uses the resident ICON88 bank when no valid retail
// file overrides it. The separate bank 102 ICON.PT1 comes from retail data.
class Pc98VisualCatalog {
public:
    void loadItemIcons(const ResourceProvider& resources);
    bool loadItemIconResource(std::string resource,
                              std::span<const std::uint8_t> bytes,
                              std::string& error);
    Pc98ItemIconLookup itemIcon(int icon) const;

    // KOSO4/PICTUER.ASM PT_CLEND_LD/FRM and PT_PROFILE_LD populate
    // the FXCLND calendar frame plus the HUD numeral/image roles that
    // source FXNUM/FXBIGN/etc. composition. Keep
    // their actual PC-98 PT1 parts; never substitute FONT.BMP digits.
    void loadHudPatterns(const ResourceProvider& resources);
    bool loadHudPatternResource(std::string resource,
                                std::span<const std::uint8_t> bytes,
                                std::string& error);
    const Pc98ItemIconImage* hudPart(std::string_view resource,
                                   std::size_t part) const noexcept;
    // Empty for valid art and for deliberately partial synthetic catalogs.
    // Production retail loading records missing/invalid required HUD parts.
    std::string hudPartDiagnostic(std::string_view resource,
                                  std::size_t part) const;

    // KOSO9/MAINLP.ASM builds NAMEIN's PC-98 screen from the original
    // FRMNAMEL/FRMNAMER and FRMBORTL/FRMBORTR/FRMBWEEK PT1 parts.
    void loadNewGameFrames(const ResourceProvider& resources);
    bool loadNewGameFrameResource(std::string resource,
                                  std::span<const std::uint8_t> bytes,
                                  std::string& error);
    const Pc98ItemIconImage* newGameFrame(std::string_view resource) const;
    std::string newGameFrameDiagnostic(std::string_view resource) const;

    // KOSO11/WIDCMND.ASM: FXCMND pattern zero is the real PC-98 nine-command
    // atlas, blitted at graph-byte origin (60,175) by WIDCMND_OPEN.
    void loadMainCommandPattern(const ResourceProvider& resources);
    bool loadMainCommandPatternResource(std::span<const std::uint8_t> bytes,
                                        std::string& error);
    const Pc98ItemIconImage* mainCommandPattern() const noexcept;
    // KOSO11/WIDCMND.ASM: appended FXCMN2 mask/image pairs are PAT_MARU
    // (40x32) and PAT_SCHEDULE (160x27). FXCMN3 provides the two disabled
    // command tiles (PAT_GIRL and PAT_CASTLE); these are ordinary image parts.
    bool loadCommandOverlayResource(std::string_view resource,
                                    std::span<const std::uint8_t> bytes,
                                    std::string& error);
    const Pc98ItemIconImage* commandCursorPattern(bool schedule) const noexcept;
    const Pc98ItemIconImage* disabledCommandPattern(bool girl) const noexcept;
    // Missing source menu art is diagnostic only after retail load has run.
    std::string mainCommandAssetDiagnostic(std::string_view resource) const;

    // KOSO4/WIDFREAM.ASM WID_FLAME_SYU_TEXT calls PT_MINI_FRAME(6):
    // SF.LBX/SSTEXT2.PT1 records 0/1 are the source mask/image pair.
    void loadSpecialTextFramePatterns(const ResourceProvider& resources);
    bool loadSpecialTextFramePatternResource(
        std::span<const std::uint8_t> bytes, std::string& error);
    const Pc98ItemIconImage* specialTextFrame() const noexcept;
    std::string specialTextFrameDiagnostic() const;

    // KOSO4/PICTUER.ASM PT_FRM_KAZARI and WIDFREAM.ASM WID_KAZARI /
    // WID_KAZA2N: WIDMULT records 4..7 are 16x16 corners; the shared thin
    // corners are records 8..11.
    void loadFrameCornerPatterns(const ResourceProvider& resources);
    bool loadFrameCornerPatternResource(std::span<const std::uint8_t> bytes,
                                        std::string& error);
    const Pc98ItemIconImage* selectorFrameCorner(
        std::size_t corner) const noexcept;
    const Pc98ItemIconImage* multiSelectFrameCorner(
        std::size_t corner) const noexcept;
    const Pc98ItemIconImage* thinFrameCorner(std::size_t corner) const noexcept;
    std::string frameCornerDiagnostic() const;

private:
    struct ItemIconBank {
        std::vector<std::optional<Pc98ItemIconImage>> parts;
        std::string error;
    };

    std::map<std::string, ItemIconBank> itemIconBanks_;
    std::map<std::string, ItemIconBank, std::less<>> hudBanks_;
    bool hudRetailLoadAttempted_{};
    std::map<std::string, std::string, std::less<>> hudLoadFailures_;
    std::map<std::string, Pc98ItemIconImage, std::less<>> newGameFrames_;
    std::array<std::optional<Pc98ItemIconImage>, 4> selectorFrameCorners_{};
    bool newGameRetailLoadAttempted_{};
    std::map<std::string, std::string, std::less<>> newGameLoadFailures_;
    std::optional<Pc98ItemIconImage> mainCommandPattern_;
    bool mainCommandRetailLoadAttempted_{};
    std::map<std::string, std::string, std::less<>> commandLoadFailures_;
    std::array<std::optional<Pc98ItemIconImage>, 2> commandCursorPatterns_{};
    std::array<std::optional<Pc98ItemIconImage>, 2> disabledCommandPatterns_{};
    std::optional<Pc98ItemIconImage> specialTextFrame_;
    bool specialTextRetailLoadAttempted_{};
    std::string specialTextLoadFailure_;
    std::array<std::optional<Pc98ItemIconImage>, 4> multiSelectFrameCorners_{};
    std::array<std::optional<Pc98ItemIconImage>, 4> thinFrameCorners_{};
    bool frameCornerRetailLoadAttempted_{};
    std::string frameCornerLoadFailure_;
};

} // namespace pm2
