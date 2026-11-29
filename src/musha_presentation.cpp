#include "pm2/musha_presentation.hpp"

#include "pm2/error.hpp"
#include "pm2/pc98_layout.hpp"
#include "pm2/pc98_video_musha.hpp"

#include <array>
#include <cstddef>

namespace pm2 {
namespace {

constexpr int kChipSize = Pc98MushaLayout::tileSizePixels;
constexpr std::size_t kBankBytes = 16384;

} // namespace

MushaDecodedBank decode_musha_bnk(std::span<const std::uint8_t> bytes) {
    if (bytes.size() != kBankBytes) {
        throw Error("Musha BNK must be exactly 16384 bytes");
    }

    MushaDecodedBank out;
    for (std::size_t chip = 0; chip < out.chips.size(); ++chip) {
        const auto chip_base = chip * 128;
        for (int y = 0; y < kChipSize; ++y) {
            std::array<std::uint16_t, 4> plane_word{};
            for (std::size_t plane = 0; plane < plane_word.size(); ++plane) {
                const auto pos = chip_base + plane * 32 +
                                 static_cast<std::size_t>(y) * 2;
                plane_word[plane] = static_cast<std::uint16_t>(
                    (static_cast<std::uint16_t>(bytes[pos]) << 8) |
                    static_cast<std::uint16_t>(bytes[pos + 1]));
            }
            for (int x = 0; x < kChipSize; ++x) {
                std::uint8_t palette_index = 0;
                const auto bit = static_cast<std::uint16_t>(1u << (15 - x));
                for (std::size_t plane = 0; plane < plane_word.size(); ++plane) {
                    if ((plane_word[plane] & bit) != 0) {
                        palette_index = static_cast<std::uint8_t>(
                            palette_index | static_cast<std::uint8_t>(1u << plane));
                    }
                }
                out.chips[chip].pixels[static_cast<std::size_t>(y) * 16 + x] =
                    palette_index;
            }
        }
    }
    return out;
}

MushaChipAddress resolve_musha_chip(std::uint16_t map_word,
                                    std::uint8_t loaded_bank_mask) {
    const auto code = static_cast<std::uint16_t>(map_word & 0x03ffu);
    const auto bank = static_cast<std::uint8_t>(code >> 7);
    const auto chip = static_cast<std::uint8_t>(code & 0x007fu);
    if (bank >= 7) {
        throw Error("Musha MAP chip selects unsupported bank 7");
    }
    if ((loaded_bank_mask & static_cast<std::uint8_t>(1u << bank)) == 0) {
        throw Error("Musha MAP chip selects unloaded bank");
    }
    return {bank, chip};
}

std::uint16_t musha_animated_map_word(MushaMapId map, std::uint16_t word) noexcept {
    // WIDMUSYA.ASM:954-969. Inclusive source chip ranges; zero pairs
    // intentionally map 0 to itself. VIEWMAP tests the four ranges in order.
    constexpr std::array<std::array<std::uint16_t, 8>, 6> ranges{{
        {{0x180,0x181,0x1c0,0x1c1,0x190,0x191,0x1d0,0x1d1}},
        {{0x180,0x19f,0x1c0,0x1df,0,0,0,0}},
        {{0x180,0x1bf,0x1c0,0x1ff,0x300,0x31f,0x340,0x35f}},
        {{0,0,0,0,0,0,0,0}},
        {{0,0,0,0,0,0,0,0}},
        {{0x180,0x181,0x1c0,0x1c1,0,0,0,0}},
    }};
    const auto region = static_cast<unsigned>(map);
    if (region < 1 || region > ranges.size()) return word;
    const auto& row = ranges[region - 1];
    const auto code = word & 0x03ffU;
    for (unsigned i = 0; i < 8; i += 2) {
        if (code >= row[i] && code <= row[i + 1]) {
            return static_cast<std::uint16_t>((word & 0xfc00U) |
                (code - row[i] + row[i ^ 2U]));
        }
    }
    return word;
}

MushaPresentationState make_musha_presentation_state(const MushaRuntime& runtime) noexcept {
    MushaPresentationState out;
    if (!runtime.active()) return out;
    const auto& field = runtime.state();
    out.active = true;
    out.map = field.map;
    out.map_x = field.map_x;
    out.map_y = field.map_y;
    out.girl_x = field.girl_x;
    out.girl_y = field.girl_y;
    out.direction = field.direction;
    out.girl_animation_phase = field.girl_animation_phase;
    out.pgrand = field.pgrand;
    out.daylight = field.daylight;
    out.camp_active = field.camp_active;
    out.camp_bank = field.camp_active ? 5 : -1;
    out.girl_visible = field.girl_visible;
    out.resources = field.resources.get();
    return out;
}

MushaGirlCellOrder musha_girl_cell_order(const MushaPresentationState& state,
                                         int sprite_column,
                                         int sprite_row) noexcept {
    if (sprite_column < 0 || sprite_column >= 2 ||
        sprite_row < 0 || sprite_row >= 3 || state.resources == nullptr) {
        return MushaGirlCellOrder::CharacterOverForegroundMask;
    }
    const auto& resources = *state.resources;
    const auto width = resources.descriptor.width;
    const auto height = resources.descriptor.height;
    if (width <= 0 || height <= 0) {
        return MushaGirlCellOrder::CharacterOverForegroundMask;
    }
    const auto expectedCells = static_cast<std::size_t>(width) *
                               static_cast<std::size_t>(height);
    if (resources.map_words.size() != expectedCells ||
        resources.attributes.size() != expectedCells) {
        return MushaGirlCellOrder::CharacterOverForegroundMask;
    }
    const int mapX = state.map_x + state.girl_x + sprite_column;
    const int mapY = state.map_y + state.girl_y + sprite_row;
    if (mapX < 0 || mapX >= width || mapY < 0 || mapY >= height) {
        return MushaGirlCellOrder::CharacterOverForegroundMask;
    }
    const auto index = static_cast<std::size_t>(mapY) *
                       static_cast<std::size_t>(width) +
                       static_cast<std::size_t>(mapX);
    const auto attribute = resources.attributes[index];
    if (attribute == 2U) return MushaGirlCellOrder::Hidden;
    if (attribute == 3U) return MushaGirlCellOrder::ForegroundMaskOverCharacter;
    if (attribute == 6U) return MushaGirlCellOrder::CharacterOverForegroundMask;

    // PUT_GIRL_ANIME checks each daughter column from its bottom row upward.
    // A zero mask below any lower daughter cell jumps out of that column, so
    // a higher cell is automatically behind the mask only when every MAP row
    // from immediately below it through the row below the bottom cell has one.
    for (int belowSpriteRow = sprite_row + 1; belowSpriteRow <= 3;
         ++belowSpriteRow) {
        const int maskY = state.map_y + state.girl_y + belowSpriteRow;
        if (maskY < 0 || maskY >= height) {
            return MushaGirlCellOrder::CharacterOverForegroundMask;
        }
        const auto belowIndex = static_cast<std::size_t>(maskY) *
                                static_cast<std::size_t>(width) +
                                static_cast<std::size_t>(mapX);
        if ((resources.map_words[belowIndex] & 0xfc00U) == 0U) {
            return MushaGirlCellOrder::CharacterOverForegroundMask;
        }
    }
    return MushaGirlCellOrder::ForegroundMaskOverCharacter;
}

bool compose_musha_field(const MushaPresentationState& state,
                         const Pc98PaletteTable& palette,
                         Image& frame,
                         std::string& error) {
    error.clear();
    if (!state.active || state.resources == nullptr) {
        error = "Musha field presentation requested without active field";
        return false;
    }
    if (!palette.active) {
        error = "Musha field presentation has no source PC-98 palette";
        return false;
    }
    const auto displayPalette = resolve_source_palette(palette);
    std::vector<std::uint8_t> indices;
    if (!Pc98VideoMusha::rasterizeIndexedFrame(state, indices, error)) {
        frame = {};
        return false;
    }

    frame.width = 640;
    frame.height = 480;
    frame.pixels.assign(indices.size() * 4U, 0U);
    // The PC-98 field occupies only the VIEWMAP tile grid. Keep the host
    // framebuffer outside that raster black even when source palette entry 0
    // is tinted; index 0 remains palette-mapped inside the field itself.
    for (int tileY = 0; tileY < Pc98MushaLayout::viewSizeTilesY; ++tileY) {
        const auto anchor = Pc98MushaLayout::screenTileAnchor(0, tileY);
        for (int tileX = 0;
             tileX < Pc98MushaLayout::columnsOnViewRow(tileY); ++tileX) {
            const int left = anchor.x + tileX * kChipSize;
            const int top = anchor.y;
            for (int y = 0; y < kChipSize; ++y) {
                const int screenY = top + y;
                if (screenY < 0 ||
                    screenY >= static_cast<int>(frame.height)) continue;
                for (int x = 0; x < kChipSize; ++x) {
                    const int screenX = left + x;
                    if (screenX < 0 ||
                        screenX >= static_cast<int>(frame.width)) continue;
                    const auto pixel = static_cast<std::size_t>(screenY) *
                                           static_cast<std::size_t>(frame.width) +
                                       static_cast<std::size_t>(screenX);
                    const auto& color =
                        displayPalette.colors[indices[pixel] & 0x0fU];
                    const auto offset = pixel * 4U;
                    frame.pixels[offset] = color.r;
                    frame.pixels[offset + 1U] = color.g;
                    frame.pixels[offset + 2U] = color.b;
                    frame.pixels[offset + 3U] = 255U;
                }
            }
        }
    }
    return true;
}

} // namespace pm2
