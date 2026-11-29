#pragma once

#include "pm2/musha_runtime.hpp"
#include "pm2/framebuffer.hpp"
#include "pm2/pc98_resource_catalog.hpp"
#include "pm2/display_palette.hpp"

#include <array>
#include <cstdint>
#include <span>
#include <string>

namespace pm2 {

struct MushaDecodedChip {
    std::array<std::uint8_t, 16 * 16> pixels{};
};

struct MushaDecodedBank {
    std::array<MushaDecodedChip, 128> chips{};
};

struct MushaChipAddress {
    std::uint8_t bank{};
    std::uint8_t chip{};
};

MushaDecodedBank decode_musha_bnk(std::span<const std::uint8_t> bytes);
MushaChipAddress resolve_musha_chip(std::uint16_t map_word,
                                    std::uint8_t loaded_bank_mask);

// WIDMUSYA map parameter table + VIEWMAP PUT_VIEW_ANIME (mask bits preserved).
std::uint16_t musha_animated_map_word(MushaMapId map, std::uint16_t word) noexcept;

struct MushaPresentationState {
    bool active{};
    MushaMapId map{MushaMapId::E0};
    int map_x{};
    int map_y{};
    int girl_x{};
    int girl_y{};
    MushaDirection direction{MushaDirection::Front};
    // Read-only source movement phase supplied by the runtime.
    std::uint8_t girl_animation_phase{};
    int pgrand{};
    int daylight{};
    // Camp entry is represented as source state. The image/call pacing remains
    // owned by the separate PC-98 presentation boundary.
    bool camp_active{};
    int camp_bank{-1};
    bool girl_visible{true};
    const MushaMapResources* resources{};
    bool alternate_background{};
};

enum class MushaGirlCellOrder : std::uint8_t {
    CharacterOverForegroundMask,
    ForegroundMaskOverCharacter,
    Hidden,
};

MushaPresentationState make_musha_presentation_state(const MushaRuntime& runtime) noexcept;
MushaGirlCellOrder musha_girl_cell_order(const MushaPresentationState& state,
                                         int sprite_column,
                                         int sprite_row) noexcept;
bool compose_musha_field(const MushaPresentationState& state,
                         const Pc98PaletteTable& palette,
                         Image& frame,
                         std::string& error);

} // namespace pm2
