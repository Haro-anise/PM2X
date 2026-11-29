#pragma once
#include <cstdint>

// Independently derived from the original MASM DATA declarations (not from
// an MZ EXE). These offsets are relative to each OBJ's PUBLIC 'DATA'
// contribution. They are NOT DOS linked DATA addresses and MUST NOT be
// passed as absolute DS:offset operands before linker ordering is proven.
// Regenerate audit/asm_data_layout_source_20261123.json with
// tools/derive_pc98_asm_data_layout.py to verify them against source.
namespace pm2::source98 {
struct PltsetData {
    static constexpr std::uint16_t crxvew = 0x0000;
    static constexpr std::uint16_t crxcns = 0x0002;
    static constexpr std::uint16_t crxbri = 0x0004;
    static constexpr std::uint16_t crxwhi = 0x0006;
    static constexpr std::uint16_t crtvew = 0x0008;
    static constexpr std::uint16_t crtcns = 0x0028;
    static constexpr std::uint16_t crtbri = 0x0048;
    static constexpr std::uint16_t crtcde = 0x0068;
    static constexpr std::uint16_t crtskp = 0x0088;
    static constexpr std::uint16_t byteSize = 0x00a8;
};
struct PltefcData {
    static constexpr std::uint16_t olcols = 0x0090;
    static constexpr std::uint16_t olcole = 0x0092;
    static constexpr std::uint16_t stcol = 0x0094;
    static constexpr std::uint16_t stpdev = 0x0096;
    static constexpr std::uint16_t stptim = 0x0098;
    static constexpr std::uint16_t stpoff = 0x009a;
    static constexpr std::uint16_t proprt = 0x009c;
    static constexpr std::uint16_t crvewStep = 0x009e;
    static constexpr std::uint16_t crcnsStep = 0x00be;
    static constexpr std::uint16_t crbriStep = 0x00de;
    static constexpr std::uint16_t crtvewFlot = 0x00fe;
    static constexpr std::uint16_t crtcnsFlot = 0x011e;
    static constexpr std::uint16_t crtbriFlot = 0x013e;
    static constexpr std::uint16_t intVCount = 0x015e;
    static constexpr std::uint16_t byteSize = 0x0186;
};
// Retail-specific *linked* offsets: each bound to ASM source labels and
// independently checked against pcrecomp decode16's original MZ instructions.
// They identify offsets inside the loaded DATA segment for retail PC-98
// PM2.EXE SHA256 5d708082bda3570580009baf7be57d20eca3d22221fa7b4b3d598010be874d06.
// These are NOT physical addresses; DS still depends on the DOS loader.
struct RetailLinkedData {
    // PLTSET.ASM C1PLSET: MOV AX, SEG PALET (loader relocation).
    static constexpr std::uint16_t relativePaletteSegment = 0x2031;
    // BBCOMPLIN (pcrecomp lift16 + live decode) loads these from DS.
    static constexpr std::uint16_t textpseg = 0x011a;
    static constexpr std::uint16_t textpofs = 0x011c;
    // KS2TBL.ASM: the five REG_* WORD declarations are contiguous.
    static constexpr std::uint16_t regAx = 0x0192;
    static constexpr std::uint16_t regBx = 0x0194;
    static constexpr std::uint16_t regCx = 0x0196;
    static constexpr std::uint16_t regDx = 0x0198;
    static constexpr std::uint16_t regSi = 0x019a;
    static constexpr std::uint16_t olcols = 0x6450;
    static constexpr std::uint16_t olcole = 0x6452;
    static constexpr std::uint16_t stcol = 0x6454;
    static constexpr std::uint16_t stpdev = 0x6456;
    static constexpr std::uint16_t stptim = 0x6458;
    static constexpr std::uint16_t stpoff = 0x645a;
    static constexpr std::uint16_t proprt = 0x645c;
    static constexpr std::uint16_t crtskp = 0x65d8;
    static constexpr std::uint16_t pltefcContributionBase =
        olcols - PltefcData::olcols;
    static constexpr std::uint16_t pltsetContributionBase =
        crtskp - PltsetData::crtskp;
};
static_assert(RetailLinkedData::pltefcContributionBase == 0x63c0);
static_assert(RetailLinkedData::pltsetContributionBase == 0x6550);
static_assert(RetailLinkedData::olcols + 2 == RetailLinkedData::olcole);
static_assert(RetailLinkedData::regAx + 2 == RetailLinkedData::regBx);

static_assert(PltsetData::crtvew + 16 * 2 == PltsetData::crtcns);
static_assert(PltsetData::crtskp + 16 * 2 == PltsetData::byteSize);
static_assert(PltefcData::olcols + 2 == PltefcData::olcole);
static_assert(PltefcData::stpoff + 2 == PltefcData::proprt);
static_assert(PltefcData::proprt + 2 == PltefcData::crvewStep);
static_assert(PltefcData::crvewStep + 16 * 2 == PltefcData::crcnsStep);
} // namespace pm2::source98
