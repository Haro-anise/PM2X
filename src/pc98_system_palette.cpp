#include "pm2/pc98_system_palette.hpp"

#include "pm2/error.hpp"
#include "pm2/pt1.hpp"

#include <cstdint>
#include <span>
#include <string>

namespace pm2 {
namespace {

// PATTAN.ASM embeds PALET.INC in PM2.EXE bank 101. This exact source table
// is needed because START.TXT selects record 0 before any PTPLT script call.
constexpr std::uint8_t kResidentPalettePt1[] = {
#include "pc98_resident_palette_bytes.inc"
};

} // namespace

const std::array<Pc98PaletteTable, 16>& pc98ResidentPaletteBank() {
    static const auto records = [] {
        const auto file = ClassicPt1Decoder::decode(
            std::span<const std::uint8_t>{kResidentPalettePt1},
            "resident bank 101 PALET.PT1");
        if (file.parts.size() != 16U) {
            throw Error("embedded PC-98 PALET.PT1 must contain 16 records");
        }

        std::array<Pc98PaletteTable, 16> decoded{};
        for (std::size_t record = 0; record < decoded.size(); ++record) {
            std::string error;
            if (!Pc98ResourceCatalog::decodePalette(
                    "PALET.PT1", static_cast<int>(record), 0,
                    file.parts[record], decoded[record], error)) {
                throw Error("invalid embedded PC-98 PALET.PT1 record " +
                            std::to_string(record) + ": " + error);
            }
        }
        return decoded;
    }();
    return records;
}

} // namespace pm2
