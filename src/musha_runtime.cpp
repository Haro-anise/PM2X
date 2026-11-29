#include "pm2/musha_runtime.hpp"

#include "pm2/error.hpp"
#include "pm2/musha_collision.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <initializer_list>
#include <limits>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

namespace pm2 {
namespace {

void writeMapWord(MushaMapResources& resources, std::size_t index,
                  std::uint16_t value) {
    if (index >= resources.map_words.size()) {
        throw Error("Musha map edit exceeds the loaded MAP resource");
    }
    resources.map_words[index] = value;
}

void writeMapPair(MushaMapResources& resources, std::size_t index,
                  std::uint16_t first) {
    writeMapWord(resources, index, first);
    writeMapWord(resources, index + 1U,
                 static_cast<std::uint16_t>(first + 1U));
}

void clearAttributePair(MushaMapResources& resources, std::size_t index) {
    if (index >= resources.attributes.size() ||
        resources.attributes.size() - index < 2U) {
        throw Error("Musha map edit exceeds the loaded ATR resource");
    }
    resources.attributes[index] = 0U;
    resources.attributes[index + 1U] = 0U;
}

void applyCampBank(MushaMapResources& resources, bool camp) {
    if ((resources.loaded_bank_mask & 0x20U) == 0U ||
        resources.normal_bank5.size() != 16384U ||
        resources.camp_bank5.size() != 16384U) {
        throw Error("Musha camp requires normal and CIPC05 bank-5 resources");
    }
    resources.banks[5] = camp ? resources.camp_bank5 : resources.normal_bank5;
}

std::uint8_t firstFootAttribute(const MushaFieldState& state) {
    if (!state.resources) return 0U;
    const auto x = state.map_x + state.girl_x;
    const auto y = state.map_y + state.girl_y + 2;
    if (x < 0 || y < 0 || x >= state.resources->descriptor.width ||
        y >= state.resources->descriptor.height) {
        return 0U;
    }
    const auto index = static_cast<std::size_t>(y) *
                           static_cast<std::size_t>(state.resources->descriptor.width) +
                       static_cast<std::size_t>(x);
    if (index >= state.resources->attributes.size()) return 0U;
    return state.resources->attributes[index];
}

void applyWestSpring(MushaMapResources& resources) {
    std::size_t cursor = 410U; // (200*2*2 + 10*2) bytes from MAP base.
    const auto write = [&resources, &cursor](
                           std::initializer_list<std::uint16_t> words) {
        for (const auto word : words) writeMapWord(resources, cursor++, word);
    };
    write({0x01f5U, 0x01f6U, 0x01f9U, 0x01faU});
    cursor += 193U; // Exact byte displacement in MAP_EDIT_WEST_SPRING.
    write({0x01a0U, 0x01a1U, 0x01a2U, 0x01a7U, 0x01a9U, 0x01a7U,
           0x01a9U, 0x01e0U, 0x01e1U, 0x01e2U, 0x01e3U});
    cursor += 189U;
    write({0x01b0U, 0x01b1U, 0x01b2U, 0x01b7U, 0x01aaU, 0x01aaU,
           0x01aaU, 0x01f0U, 0x01f1U, 0x01f2U, 0x01f3U});
}

void applyNorth3Star(MushaMapResources& resources, int guardianStar) {
    constexpr std::array<std::uint8_t, 10> kChipStart{
        0x44U, 0x07U, 0x40U, 0x0bU, 0x42U,
        0x05U, 0x09U, 0x03U, 0x0dU, 0x46U,
    };
    if (guardianStar < 0 || guardianStar >= static_cast<int>(kChipStart.size())) {
        throw Error("Musha guardian-star value is outside the native edit table");
    }
    const auto start = static_cast<std::uint16_t>(
        0x0100U | kChipStart[static_cast<std::size_t>(guardianStar)]);
    for (std::size_t row = 0; row < 4U; ++row) {
        writeMapPair(resources, 737U + row * 40U,
                     static_cast<std::uint16_t>(start + row * 0x10U));
    }
}

void applyNorth3StarStairs(MushaMapResources& resources) {
    for (std::size_t row = 0; row < 10U; ++row) {
        const auto index = 2177U + row * 40U;
        writeMapWord(resources, index, 1U);
        writeMapWord(resources, index + 1U, 1U);
        clearAttributePair(resources, index);
    }
}

void applyNorth3BushinStairs(MushaMapResources& resources) {
    constexpr std::array<std::uint16_t, 7> kTiles{
        0x0056U, 0x0066U, 0x0076U, 0x0086U,
        0x0096U, 0x00a6U, 0x00b6U,
    };
    for (std::size_t row = 0; row < kTiles.size(); ++row) {
        writeMapPair(resources, 2776U + row * 40U, kTiles[row]);
    }
    for (std::size_t row = 0; row < 10U; ++row) {
        const auto index = 3016U + row * 40U;
        writeMapWord(resources, index, 1U);
        writeMapWord(resources, index + 1U, 1U);
        clearAttributePair(resources, index);
    }
}

std::optional<std::pair<int, int>> treasurePosition(MushaMapId map,
                                                     std::size_t slot) {
    constexpr std::array<std::pair<int, int>, 3> kEast{{
        {110, 53}, {73, 19}, {70, 19},
    }};
    constexpr std::array<std::pair<int, int>, 4> kWest{{
        {97, 19}, {77, 27}, {75, 77}, {146, 54},
    }};
    constexpr std::array<std::pair<int, int>, 3> kSouth{{
        {9, 45}, {107, 92}, {134, 134},
    }};
    constexpr std::array<std::pair<int, int>, 3> kNorth2{{
        {32, 70}, {86, 27}, {111, 31},
    }};
    switch (map) {
    case MushaMapId::E0:
        if (slot < kEast.size()) return kEast[slot];
        break;
    case MushaMapId::W0:
        if (slot < kWest.size()) return kWest[slot];
        break;
    case MushaMapId::S0:
        if (slot < kSouth.size()) return kSouth[slot];
        break;
    case MushaMapId::N2:
        if (slot < kNorth2.size()) return kNorth2[slot];
        break;
    case MushaMapId::N1:
    case MushaMapId::N3:
        break;
    }
    return std::nullopt;
}

void applyTreasureEdit(MushaMapResources& resources, std::size_t slot,
                       bool open) {
    const auto position = treasurePosition(resources.descriptor.id, slot);
    if (!position) return;
    const auto [x, y] = *position;
    const auto width = static_cast<std::size_t>(resources.descriptor.width);
    const auto index = static_cast<std::size_t>(y) * width +
                       static_cast<std::size_t>(x);
    if (index >= resources.map_words.size() ||
        resources.map_words.size() - index < 2U) {
        throw Error("Musha treasure edit exceeds the loaded MAP resource");
    }
    switch (resources.descriptor.id) {
    case MushaMapId::E0:
        writeMapPair(resources, index,
                     static_cast<std::uint16_t>(0x0300U +
                         (open ? 0x79U : 0x77U)));
        break;
    case MushaMapId::W0:
        writeMapPair(resources, index, open ? 0x005cU : 0x004cU);
        break;
    case MushaMapId::S0: {
        const auto first = static_cast<std::uint16_t>(
            resources.map_words[index] & 0x03ffU);
        const auto second = static_cast<std::uint16_t>(
            resources.map_words[index + 1U] & 0x03ffU);
        writeMapWord(resources, index, static_cast<std::uint16_t>(
            first | (open ? 0xe400U : 0xdc00U)));
        writeMapWord(resources, index + 1U, static_cast<std::uint16_t>(
            second | (open ? 0xe800U : 0xe000U)));
        break;
    }
    case MushaMapId::N2:
        writeMapPair(resources, index, open ? 0x011eU : 0x010eU);
        break;
    case MushaMapId::N1:
    case MushaMapId::N3:
        break;
    }
}

void applyMapEdits(MushaMapResources& resources, std::uint8_t mutationFlags,
                   const std::array<std::uint8_t, 5>& treasureState,
                   int guardianStar) {
    const auto map = resources.descriptor.id;
    if ((mutationFlags & 0x01U) != 0U && map == MushaMapId::W0)
        applyWestSpring(resources);
    if ((mutationFlags & 0x02U) != 0U && map == MushaMapId::N3)
        applyNorth3Star(resources, guardianStar);
    if ((mutationFlags & 0x04U) != 0U && map == MushaMapId::N3)
        applyNorth3StarStairs(resources);
    if ((mutationFlags & 0x08U) != 0U && map == MushaMapId::N3)
        applyNorth3BushinStairs(resources);
    for (std::size_t slot = 0; slot < treasureState.size(); ++slot) {
        if (treasureState[slot] == 1U) applyTreasureEdit(resources, slot, true);
        else if (treasureState[slot] == 2U) applyTreasureEdit(resources, slot, false);
    }
}

void commitAxis(int& origin, int& local, int delta,
                int softMin, int softMax,
                int edgeMax, int originMax) {
    if (delta < 0) {
        const auto previousLocal = local;
        local += delta;
        if (local >= softMin) return;
        local = previousLocal;
        origin += delta;
        if (origin >= 0) return;
        origin = 0;
        local += delta;
        if (local < 0) local = 0;
        return;
    }

    if (delta > 0) {
        const auto previousLocal = local;
        local += delta;
        if (local <= softMax) return;
        local = previousLocal;
        origin += delta;
        if (origin <= originMax) return;
        origin = originMax;
        local += delta;
        if (local > edgeMax) local = edgeMax;
    }
}

void advanceGirlAnimationIfMoved(MushaFieldState& state,
                                 int previousAbsoluteX,
                                 int previousAbsoluteY) noexcept {
    if (state.map_x + state.girl_x != previousAbsoluteX ||
        state.map_y + state.girl_y != previousAbsoluteY) {
        state.girl_animation_phase ^= 1U;
    }
}

} // namespace

void MushaRuntime::validate_position(const MushaMapDescriptor& descriptor,
                                     int map_x, int map_y,
                                     int girl_x, int girl_y) {
    if (map_x < 0 || map_y < 0 || girl_x < 0 || girl_y < 0) {
        throw Error("Musha field position contains a negative coordinate");
    }
    const auto absolute_x = map_x + girl_x;
    const auto absolute_y = map_y + girl_y;
    if (absolute_x < 0 || absolute_x >= descriptor.width ||
        absolute_y < 0 || absolute_y >= descriptor.height) {
        throw Error("Musha field position is outside map dimensions");
    }
}

void MushaRuntime::enter(MushaMapResources resources,
                         const MushaInitParams& params) {
    if (resources.descriptor.id != params.map) {
        throw Error("Musha field init map id does not match loaded resources");
    }
    if (resources.loaded_bank_mask != params.chip_bank_mask) {
        throw Error("Musha field init bank mask does not match loaded resources");
    }
    validate_position(resources.descriptor,
                      params.map_x, params.map_y,
                      params.girl_x, params.girl_y);

    MushaFieldState next;
    next.active = true;
    next.map = params.map;
    next.map_x = params.map_x;
    next.map_y = params.map_y;
    next.girl_x = params.girl_x;
    next.girl_y = params.girl_y;
    next.chip_bank_mask = params.chip_bank_mask;
    // WIDMUSYA's resident day/night tables initially hold 240 V-SYNC ticks;
    // MUSYAE's child header starts EFC_FALLS_LEN at one.
    next.day_budget = state_.day_budget;
    next.night_budget = state_.night_budget;
    next.saved_remaining_time = state_.saved_remaining_time;
    next.remaining_time = state_.remaining_time;
    next.fall_effect_length = 1;
    next.resources = std::make_shared<MushaMapResources>(std::move(resources));
    state_ = std::move(next);
    walking_ = false;
    slip_active_ = false;
    last_direction_x_ = 1;
    last_direction_y_ = 1;
    resetMovementTimer();
    effect_steps_.clear();
    last_effect_tick_.reset();
}

void MushaRuntime::leave() noexcept {
    state_ = MushaFieldState{};
    walking_ = false;
    slip_active_ = false;
    last_direction_x_ = 0;
    last_direction_y_ = 0;
    last_accounted_tick_.reset();
    resetMovementTimer();
    effect_steps_.clear();
    last_effect_tick_.reset();
}

void MushaRuntime::relocate(const MushaRelocate& request) {
    if (!state_.active || !state_.resources) {
        throw Error("Musha relocate requested without an active field");
    }
    if (state_.active_effect != 0) {
        throw Error("Musha relocate cannot interrupt a blocking field effect");
    }
    validate_position(state_.resources->descriptor,
                      request.map_x, request.map_y,
                      request.girl_x, request.girl_y);

    const auto previousAbsoluteX = state_.map_x + state_.girl_x;
    const auto previousAbsoluteY = state_.map_y + state_.girl_y;
    state_.map_x = request.map_x;
    state_.map_y = request.map_y;
    state_.girl_x = request.girl_x;
    state_.girl_y = request.girl_y;
    advanceGirlAnimationIfMoved(state_, previousAbsoluteX, previousAbsoluteY);
    state_.source_mode = request.source_mode;
    state_.shift_mode = request.source_mode;
    state_.map_switch_pending_relocation = false;
}

void MushaRuntime::repeat_selector_girl_animation() noexcept {
    if (state_.active) state_.girl_animation_phase ^= 1U;
}

void MushaRuntime::begin_scripted_shift() noexcept {
    // VIEWMAP MAP_SHIFT/VRAM98START clear MOUSE_DIR_X/Y, not GIRL_DIR.
    resetMovementTimer();
    state_.walk_vram_flag = false;
}

void MushaRuntime::finish_scripted_shift(int count) noexcept {
    state_.shift_mode = count;
    state_.walk_vram_flag = false;
}

void MushaRuntime::shift(const MushaShift& request) {
    if (!state_.active || !state_.resources) {
        throw Error("Musha shift requested without an active field");
    }
    if (state_.map_switch_pending_relocation) {
        throw Error("Musha map switch requires its source relocation before shift");
    }
    if (request.count < 0) {
        throw Error("Musha shift count cannot be negative");
    }

    const auto shifted = [count = request.count](int value, int delta) {
        const auto result = static_cast<long long>(value) +
                            static_cast<long long>(delta) * count;
        if (result < std::numeric_limits<int>::min() ||
            result > std::numeric_limits<int>::max()) {
            throw Error("Musha shift coordinate overflow");
        }
        return static_cast<int>(result);
    };

    const auto mapX = shifted(state_.map_x, request.map_dx);
    const auto mapY = shifted(state_.map_y, request.map_dy);
    const auto girlX = shifted(state_.girl_x, request.girl_dx);
    const auto girlY = shifted(state_.girl_y, request.girl_dy);
    validate_position(state_.resources->descriptor, mapX, mapY, girlX, girlY);

    const auto absoluteDeltaX = static_cast<long long>(request.map_dx) +
                                request.girl_dx;
    const auto absoluteDeltaY = static_cast<long long>(request.map_dy) +
                                request.girl_dy;
    if (request.count % 2 != 0 &&
        (absoluteDeltaX != 0 || absoluteDeltaY != 0)) {
        state_.girl_animation_phase ^= 1U;
    }

    // Source op13 repeats the same map/player delta DI times. Publish only the
    // terminal logical state; animation/interpolation remains presentation-only.
    state_.map_x = mapX;
    state_.map_y = mapY;
    state_.girl_x = girlX;
    state_.girl_y = girlY;
    state_.shift_mode = request.count;
    if (request.count > 0) {
        // MAP_SHIFT brackets its page work in VRAM98START/STOP, which leaves
        // the shared source flag at phase zero when control returns.
        state_.walk_vram_flag = false;
    }
}

void MushaRuntime::set_direction(MushaDirection direction) noexcept {
    state_.direction = direction;
}

void MushaRuntime::set_fall_effect_length(int length) {
    if (length < 0) throw Error("Musha fall effect length cannot be negative");
    state_.fall_effect_length = length;
}

void MushaRuntime::set_camp_state(int camp) {
    if (!state_.active || !state_.resources) {
        throw Error("Musha camp state requested without an active field");
    }
    if (camp != 1 && camp != 2) {
        throw Error("Musha camp state is outside retail domain 1..2");
    }
    if (camp == 1) {
        if (!state_.camp_active) {
            auto replacement =
                std::make_shared<MushaMapResources>(*state_.resources);
            applyCampBank(*replacement, true);
            state_.resources = std::move(replacement);
            state_.camp_saved_direction = state_.direction;
            state_.camp_active = true;
            state_.direction = MushaDirection::Front;
        }
    } else if (state_.camp_active) {
        auto replacement = std::make_shared<MushaMapResources>(*state_.resources);
        applyCampBank(*replacement, false);
        state_.resources = std::move(replacement);
        state_.direction = state_.camp_saved_direction;
        state_.camp_saved_direction = MushaDirection::Front;
        state_.camp_active = false;
    }
    state_.camp_state = camp;
}

void MushaRuntime::set_daylight(int operation) {
    if (operation < 1 || operation > 4) {
        throw Error("Musha daylight operation is outside retail domain 1..4");
    }
    state_.daylight = operation;
}

void MushaRuntime::set_guardian_star(int value) {
    // WWMUSYA(20) mirrors the source P_SYUGOSEI value into the field module.
    // P_SYUGOSEI remains canonical gameplay state; this is a derived Musha copy.
    if (value < 0 || value > 9) {
        throw Error("Musha guardian-star value is outside the native edit table");
    }
    state_.guardian_star = value;
}

void MushaRuntime::select_map(MushaMapId map, std::uint8_t chip_bank_mask,
                              const MushaResourceStore& resources) {
    if (!state_.active || !state_.resources) {
        throw Error("Musha map switch requested without an active field");
    }
    if (state_.map_switch_pending_relocation || state_.active_effect != 0) {
        throw Error("Musha map switch is already pending a canonical boundary");
    }

    // MAP, ATR and the selected BNK set are loaded and edits reapplied before
    // publishing any part of the target field. Source selector 10 keeps the
    // old coordinates until the following selector 5 relocation.
    auto replacement = resources.load(map, chip_bank_mask);
    applyMapEdits(replacement, state_.map_mutation_flags,
                  state_.treasure_state, state_.guardian_star);
    if (state_.camp_active) applyCampBank(replacement, true);
    state_.map = map;
    state_.chip_bank_mask = chip_bank_mask;
    state_.resources =
        std::make_shared<MushaMapResources>(std::move(replacement));
    state_.map_switch_pending_relocation = true;
}

void MushaRuntime::apply_map_mutation(int operation) {
    if (!state_.active || !state_.resources) {
        throw Error("Musha map edit requested without an active field");
    }
    if (state_.active_effect != 0) {
        throw Error("Musha map edit cannot interrupt a blocking field effect");
    }
    if (operation < 1 || operation > 14) {
        throw Error("Musha map edit operation is outside retail domain 1..14");
    }

    auto flags = state_.map_mutation_flags;
    auto treasure = state_.treasure_state;
    if (operation <= 4) {
        flags = static_cast<std::uint8_t>(flags |
            static_cast<std::uint8_t>(1U << static_cast<unsigned>(operation - 1)));
    } else {
        const auto slot = operation <= 9 ? operation - 5 : operation - 10;
        treasure[static_cast<std::size_t>(slot)] = 1U;
    }

    auto replacement = std::make_shared<MushaMapResources>(*state_.resources);
    applyMapEdits(*replacement, flags, treasure, state_.guardian_star);
    state_.map_mutation_flags = flags;
    state_.treasure_state = treasure;
    state_.resources = std::move(replacement);
}

std::vector<MushaRuntime::FieldEffectStep> MushaRuntime::build_effect_steps(
    int effect, int fall_length) {
    using Step = FieldEffectStep;
    std::vector<Step> steps;
    const auto repeat = [&steps](int count, int waitTicks,
                                 int girlDx = 0, int girlDy = 0,
                                 bool holeExitX = false,
                                 bool scrollDown = false) {
        for (int i = 0; i < count; ++i) {
            steps.push_back(Step{waitTicks, girlDx, girlDy,
                                 holeExitX, scrollDown});
        }
    };
    switch (effect) {
    case 1: // MAP_EFC_TO_HOLE: four anime1 waits.
        repeat(4, 7);
        break;
    case 2: // MAP_EFC_FROM_HOLE: 4+4+4 anime3 waits.
        repeat(4, 4);
        repeat(4, 4, 0, -1);
        for (int i = 0; i < 4; ++i)
            steps.push_back(Step{4, 0, 1, i < 2, false});
        break;
    case 3: // Five girl frames, then 24 map-background frames.
        repeat(5, 7);
        repeat(24, 7);
        break;
    case 4: // MAP_EFC_FROM_MARSH: four anime1 waits.
        repeat(4, 7);
        break;
    case 5: // Open camp is a source RET.
    case 6: // Close camp is a source RET.
        break;
    case 7: // Falls: shifts (2, length-2, 2, 2), depth 3, then 12 frames.
        repeat(2, 7, 0, 0, false, true);
        if (fall_length > 2) repeat(fall_length - 2, 7, 0, 0, false, true);
        repeat(2, 7, 0, 0, false, true);
        repeat(3, 7);
        repeat(12, 7);
        repeat(2, 7, 0, 0, false, true);
        break;
    case 8: // Up and down out share the three-frame source routine.
    case 9:
    case 13: // Left and right share the same three-frame out routine.
    case 14:
        repeat(3, 7);
        break;
    case 10: // From up: four setup/redraw waits, then three Y increments.
        repeat(4, 7);
        repeat(3, 7, 0, 1);
        break;
    case 11: // From down: same timing and three Y decrements.
        repeat(4, 7);
        repeat(3, 7, 0, -1);
        break;
    case 12: // North falls: depth 2 with 12 snow frames and a 28 tick pause.
        repeat(1, 7, 0, 0, false, true);
        if (fall_length > 2) repeat(fall_length - 2, 7, 0, 0, false, true);
        repeat(2, 7, 0, 0, false, true);
        repeat(2, 7);
        repeat(12, 7);
        repeat(1, 28);
        repeat(2, 7, 0, 0, false, true);
        break;
    case 15: // BUSIN moves the girl down six times, each at TIME_MAP_SHIFT.
        repeat(6, 7, 0, 1);
        break;
    default:
        throw Error("Musha field effect id is outside retail domain 1..15");
    }
    return steps;
}

void MushaRuntime::begin_effect_step() {
    if (state_.effect_step < 0 ||
        static_cast<std::size_t>(state_.effect_step) >= effect_steps_.size()) {
        throw Error("Musha field effect step is outside its source sequence");
    }
    const auto& step = effect_steps_[static_cast<std::size_t>(state_.effect_step)];
    const auto previousAbsoluteX = state_.map_x + state_.girl_x;
    const auto previousAbsoluteY = state_.map_y + state_.girl_y;
    if (step.scroll_down) {
        commitAxis(state_.map_y, state_.girl_y, 1,
                   4, 16, 21, state_.resources->descriptor.height - 24);
    } else {
        auto dx = step.girl_dx;
        if (step.hole_exit_x) {
            dx = state_.direction == MushaDirection::Left ? -1 : 1;
        }
        state_.girl_x += dx;
        state_.girl_y += step.girl_dy;
    }
    validate_position(state_.resources->descriptor,
                      state_.map_x, state_.map_y,
                      state_.girl_x, state_.girl_y);
    advanceGirlAnimationIfMoved(state_, previousAbsoluteX, previousAbsoluteY);
}

void MushaRuntime::finish_field_effect() noexcept {
    if (state_.active_effect == 1) state_.girl_visible = false;
    state_.active_effect = 0;
    state_.effect_step = 0;
    state_.effect_wait_ticks = 0;
    effect_steps_.clear();
    last_effect_tick_.reset();
}

bool MushaRuntime::apply_field_effect(int effect, std::uint64_t host_tick) {
    if (!state_.active || !state_.resources) {
        throw Error("Musha field effect requested without an active field");
    }
    if (effect < 1 || effect > 15) {
        throw Error("Musha field effect id is outside retail domain 1..15");
    }
    if (state_.map_switch_pending_relocation) {
        throw Error("Musha field effect requires the source map relocation first");
    }

    if (state_.active_effect == 0) {
        auto steps = build_effect_steps(effect, state_.fall_effect_length);
        if (steps.empty()) return true;
        effect_steps_ = std::move(steps);
        state_.active_effect = effect;
        state_.effect_step = 0;
        state_.effect_wait_ticks = effect_steps_.front().wait_ticks;
        last_effect_tick_ = host_tick;
        if (effect == 2) {
            state_.pgrand = 0;
            state_.girl_visible = true;
        } else if (effect == 4) {
            state_.pgrand = -1;
        }
        begin_effect_step();
        return false;
    }

    if (state_.active_effect != effect) {
        throw Error("Musha blocking field effect was retried with a different id");
    }
    if (effect_steps_.empty()) {
        effect_steps_ = build_effect_steps(effect, state_.fall_effect_length);
    }
    if (!last_effect_tick_) {
        last_effect_tick_ = host_tick;
        return false;
    }
    if (host_tick < *last_effect_tick_) {
        return false;
    }
    auto elapsed = host_tick - *last_effect_tick_;
    while (elapsed >= static_cast<std::uint64_t>(state_.effect_wait_ticks)) {
        const auto completedWait =
            static_cast<std::uint64_t>(state_.effect_wait_ticks);
        elapsed -= completedWait;
        *last_effect_tick_ += completedWait;
        ++state_.effect_step;
        if (static_cast<std::size_t>(state_.effect_step) >= effect_steps_.size()) {
            finish_field_effect();
            return true;
        }
        state_.effect_wait_ticks =
            effect_steps_[static_cast<std::size_t>(state_.effect_step)].wait_ticks;
        begin_effect_step();
    }
    state_.effect_wait_ticks -= static_cast<int>(elapsed);
    last_effect_tick_ = host_tick;
    return false;
}

void MushaRuntime::set_time_budgets(int day_budget, int night_budget) {
    if (day_budget < 0 || night_budget < 0 || day_budget > 0xffff || night_budget > 0xffff) {
        throw Error("Musha time budget must be a WORD");
    }
    state_.day_budget = day_budget;
    state_.night_budget = night_budget;
}

void MushaRuntime::set_rpg_mode(bool enabled) noexcept {
    state_.rpg_mode = enabled;
}

void MushaRuntime::clear_remaining_time() noexcept {
    // WIDMUSYA MUSYA_TIMECLEAR changes the parent WORD only.
    state_.saved_remaining_time = 0;
}

void MushaRuntime::advance_clock(std::uint64_t host_tick) noexcept {
    // V98TIMER decrements VSYNC5 even outside the child call. Ignore stale
    // ticks and never debit twice when the session and adapter share a tick.
    if (last_accounted_tick_ && host_tick < *last_accounted_tick_) return;
    if (last_accounted_tick_) {
        const auto elapsed = host_tick - *last_accounted_tick_;
        state_.remaining_time -= static_cast<int>(std::min<std::uint64_t>(
            elapsed, static_cast<std::uint64_t>(state_.remaining_time)));
    }
    last_accounted_tick_ = host_tick;
}

void MushaRuntime::finishWalkTimer() noexcept {
    // WIDMUSYA reads DX from CHILD_PROCESS_TIMER_RD after child return.
    state_.saved_remaining_time = state_.remaining_time;
    walking_ = false;
}

void MushaRuntime::resetMovementTimer() noexcept {
    next_movement_tick_.reset();
    pending_movement_x_ = 0;
    pending_movement_y_ = 0;
}

MushaAbiSnapshot MushaRuntime::abi_snapshot() const noexcept {
    return MushaAbiSnapshot{
        state_.map_x + state_.girl_x,
        state_.map_y + state_.girl_y,
        static_cast<int>(state_.direction),
        state_.pgrand,
        state_.musx,
        state_.musy,
        state_.original_dir_x,
        state_.original_dir_y,
    };
}

void MushaRuntime::reload_resources(const MushaResourceStore& resources) {
    if (!state_.active || !state_.resources) {
        throw Error("Musha reload requested without an active field");
    }

    // Resource-derived state is rebuilt transactionally. Nothing in the
    // canonical field state changes unless the replacement validates fully.
    auto replacement = resources.load(state_.map, state_.chip_bank_mask);
    applyMapEdits(replacement, state_.map_mutation_flags,
                  state_.treasure_state, state_.guardian_star);
    if (state_.camp_active) applyCampBank(replacement, true);
    if (!state_.map_switch_pending_relocation) {
        validate_position(replacement.descriptor, state_.map_x, state_.map_y,
                          state_.girl_x, state_.girl_y);
    }
    state_.resources = std::make_shared<MushaMapResources>(std::move(replacement));
}

void MushaRuntime::reload_map_data(const MushaResourceStore& resources) {
    if (!state_.active || !state_.resources) {
        throw Error("Musha map-data reload requested without an active field");
    }
    auto replacement = resources.reload_map_data(*state_.resources);
    applyMapEdits(replacement, state_.map_mutation_flags,
                  state_.treasure_state, state_.guardian_star);
    if (!state_.map_switch_pending_relocation) {
        validate_position(replacement.descriptor, state_.map_x, state_.map_y,
                          state_.girl_x, state_.girl_y);
    }
    state_.resources = std::make_shared<MushaMapResources>(std::move(replacement));
}

MushaStepResult MushaRuntime::step(const MushaStepRequest& request) {
    if (!state_.active || !state_.resources) {
        throw Error("Musha step requested without an active field");
    }
    if (state_.map_switch_pending_relocation) {
        throw Error("Musha field step requires the source relocation after map switch");
    }
    if (state_.active_effect != 0) {
        throw Error("Musha field step cannot interrupt a blocking field effect");
    }

    advance_clock(request.host_tick);
    state_.source_mode = request.source_mode;
    if (request.source_mode >= 1 && request.source_mode <= 4) {
        // RPGLOP passes DAYLIGHT through WWMUSYA(3, DAYLIGHT). Keep the
        // active DAYRPG/NIGHTRPG phase in the presentation view as the source
        // day/night operation starts; selector 18 is also used by explicit
        // transition scripts.
        state_.daylight = request.source_mode;
    }
    const auto snapshot = [this] { return abi_snapshot(); };
    const auto captureWalkSensitivity = [this, &request] {
        // WIDMUSYA PARASET copies the parent word into MUSYAE.COM before
        // each walk call; the child keeps that word while its MAP_MOVE loop
        // yields and resumes. MOVX semantics retain only the low word.
        state_.walk_sensitivity = static_cast<int>(
            static_cast<std::uint16_t>(request.walk_sensitivity));
    };

    if (request.source_mode == 6 || request.source_mode == 7) {
        return {true, MushaStepStatus::Normal, snapshot()};
    }

    if (request.source_mode == 1) {
        if (!walking_) {
            captureWalkSensitivity();
            state_.walking_step_count = 0;
            state_.walk_vram_flag = false;
            state_.remaining_time = state_.day_budget;
            walking_ = true;
            resetMovementTimer();
        }
    } else if (request.source_mode == 2) {
        if (!walking_) {
            captureWalkSensitivity();
            state_.walking_step_count = 0;
            state_.walk_vram_flag = false;
            state_.remaining_time = state_.night_budget;
            walking_ = true;
            resetMovementTimer();
        }
    } else if (request.source_mode == 5) {
        if (!walking_) {
            state_.remaining_time = state_.saved_remaining_time;
            captureWalkSensitivity();
            state_.walking_step_count = 0;
            state_.walk_vram_flag = false;
            walking_ = true;
            resetMovementTimer();
        }
    } else if (request.source_mode == 3 || request.source_mode == 4) {
        if (!walking_) {
            captureWalkSensitivity();
            state_.walking_step_count = 0;
            state_.walk_vram_flag = false;
            // WIDMUSYA MUSYA_WALK_EVENING/MORNING calls the child timer
            // with TIME_EVENING/TIME_MORNING = 60*2, independently of the
            // exhausted day/night budget.
            state_.remaining_time = 60 * 2;
            walking_ = true;
            resetMovementTimer();
        }
    } else {
        throw Error("unsupported Musha step source mode");
    }

    // VIEW_SLIP is an internal timer loop. It ignores polled direction input
    // until the first-foot ATR leaves 4/5, the saved direction is zero, or a
    // blocked step restores the saved location. A final timer wait observes
    // ordinary terrain before the outer MAP_MOVE input loop resumes.
    if (slip_active_) {
        if (next_movement_tick_ && request.host_tick < *next_movement_tick_) {
            return {false, MushaStepStatus::Normal, snapshot()};
        }
        const auto atr = firstFootAttribute(state_);
        const auto slipX = atr == 4U ? last_direction_x_ : 0;
        const auto slipY = atr == 5U ? last_direction_y_ : 0;
        if ((atr != 4U && atr != 5U) || (slipX == 0 && slipY == 0)) {
            slip_active_ = false;
            pending_movement_x_ = 0;
            pending_movement_y_ = 0;
        } else {
            next_movement_tick_ = request.host_tick + 7U;
            const MushaCollision collision;
            const auto result = collision.evaluate(*state_.resources, state_,
                                                    slipX, slipY,
                                                    last_direction_x_,
                                                    last_direction_y_,
                                                    false);
            if (!result.passable) {
                if (!state_.camp_active &&
                    (result.delta_x != 0 || result.delta_y != 0)) {
                    state_.direction = result.direction;
                }
                state_.walk_vram_flag = !state_.walk_vram_flag;
                slip_active_ = false;
                pending_movement_x_ = 0;
                pending_movement_y_ = 0;
                return {false, MushaStepStatus::Normal, snapshot()};
            }
            const auto previousAbsoluteX = state_.map_x + state_.girl_x;
            const auto previousAbsoluteY = state_.map_y + state_.girl_y;
            const auto oldPgrand = state_.pgrand;
            commitAxis(state_.map_x, state_.girl_x, result.delta_x,
                       4, 20, 26, state_.resources->descriptor.width - 28);
            commitAxis(state_.map_y, state_.girl_y, result.delta_y,
                       4, 16, 21, state_.resources->descriptor.height - 24);
            if (!state_.camp_active) state_.direction = result.direction;
            state_.musx = result.delta_x;
            state_.musy = result.delta_y;
            state_.pgrand = result.pgrand;
            if (result.delta_x != 0) {
                if (oldPgrand == 0 && result.pgrand == -1) {
                    ++state_.girl_y;
                } else if (oldPgrand == -1 && result.pgrand == 0) {
                    --state_.girl_y;
                }
            }
            advanceGirlAnimationIfMoved(state_, previousAbsoluteX,
                                        previousAbsoluteY);
            state_.walk_vram_flag = !state_.walk_vram_flag;
            if (result.place_event) {
                slip_active_ = false;
                finishWalkTimer();
                state_.walking_step_count = 0;
                state_.walk_vram_flag = false;
                resetMovementTimer();
                return {true, MushaStepStatus::PlaceEvent, snapshot()};
            }
            return {false, MushaStepStatus::Normal, snapshot()};
        }
    }

    // MAP_MOVE checks timeout and EVENT50 only when VRAM98FLAG is zero.
    // VRAM98START resets that flag, then each timer-expired map redraw toggles
    // it; phase one therefore runs one more input/timer cycle before checks.
    if (!state_.walk_vram_flag) {
        if (state_.remaining_time <= 0) {
            finishWalkTimer();
            state_.walking_step_count = 0;
            state_.walk_vram_flag = false;
            resetMovementTimer();
            return {true, MushaStepStatus::TimeExhausted, snapshot()};
        }

        if (state_.walking_step_count >= 80) {
            state_.walking_step_count = 0;
            if (state_.walk_sensitivity >= 150) {
                if (!request.walk_event_roll) {
                    throw Error("Musha EVENT50 requires its source random service");
                }
                const auto roll = request.walk_event_roll();
                if (roll < 1 || roll > 100) {
                    throw Error("Musha EVENT50 random value is outside 1..100");
                }
                const auto threshold = state_.walk_sensitivity >= 400 ? 10 : 6;
                if (roll < threshold) {
                    finishWalkTimer();
                    state_.walk_vram_flag = false;
                    resetMovementTimer();
                    return {true, MushaStepStatus::PickupOrSpecial, snapshot()};
                }
            }
        }
    }

    if (request.input && request.input->back) {
        finishWalkTimer();
        state_.walking_step_count = 0;
        state_.walk_vram_flag = false;
        resetMovementTimer();
        return {true, MushaStepStatus::Camp, snapshot()};
    }

    const auto inputDx = request.input
        ? std::clamp(request.input->source_dx.value_or(
              int(request.input->right) - int(request.input->left)), -2, 2)
        : 0;
    const auto inputDy = request.input
        ? std::clamp(request.input->source_dy.value_or(
              int(request.input->down) - int(request.input->up)), -2, 2)
        : 0;
    state_.original_dir_x = inputDx;
    state_.original_dir_y = inputDy;
    pending_movement_x_ = std::clamp(pending_movement_x_ + inputDx,
                                    -32768, 32767);
    pending_movement_y_ = std::clamp(pending_movement_y_ + inputDy,
                                    -32768, 32767);

    if (next_movement_tick_ && request.host_tick < *next_movement_tick_) {
        return {false, MushaStepStatus::Normal, snapshot()};
    }

    const auto dx = (pending_movement_x_ > 0) - (pending_movement_x_ < 0);
    const auto dy = (pending_movement_y_ > 0) - (pending_movement_y_ < 0);
    pending_movement_x_ = 0;
    pending_movement_y_ = 0;
    next_movement_tick_ = request.host_tick + 7U;
    if (dx == 0 && dy == 0) {
        state_.walk_vram_flag = !state_.walk_vram_flag;
        return {false, MushaStepStatus::Normal, snapshot()};
    }

    const MushaCollision collision;
    const auto result = collision.evaluate(*state_.resources, state_, dx, dy,
                                           last_direction_x_,
                                           last_direction_y_);
    if (result.delta_x != 0) last_direction_x_ = result.delta_x;
    if (result.delta_y != 0) last_direction_y_ = result.delta_y;
    if (!result.passable) {
        if (!state_.camp_active &&
            (result.delta_x != 0 || result.delta_y != 0)) {
            state_.direction = result.direction;
        }
        state_.walk_vram_flag = !state_.walk_vram_flag;
        return {false, MushaStepStatus::Normal, snapshot()};
    }

    const auto previousAbsoluteX = state_.map_x + state_.girl_x;
    const auto previousAbsoluteY = state_.map_y + state_.girl_y;
    const auto oldPgrand = state_.pgrand;
    commitAxis(state_.map_x, state_.girl_x, result.delta_x,
               4, 20, 26, state_.resources->descriptor.width - 28);
    commitAxis(state_.map_y, state_.girl_y, result.delta_y,
               4, 16, 21, state_.resources->descriptor.height - 24);
    if (!state_.camp_active) state_.direction = result.direction;
    state_.musx = result.delta_x;
    state_.musy = result.delta_y;
    state_.pgrand = result.pgrand;

    if (result.delta_x != 0) {
        if (oldPgrand == 0 && result.pgrand == -1) {
            ++state_.girl_y;
        } else if (oldPgrand == -1 && result.pgrand == 0) {
            --state_.girl_y;
        }
    }
    advanceGirlAnimationIfMoved(state_, previousAbsoluteX, previousAbsoluteY);
    state_.walk_vram_flag = !state_.walk_vram_flag;

    slip_active_ = firstFootAttribute(state_) == 4U ||
                    firstFootAttribute(state_) == 5U;
    if (!slip_active_ &&
        (state_.map_x + state_.girl_x != previousAbsoluteX ||
         state_.map_y + state_.girl_y != previousAbsoluteY)) {
        ++state_.walking_step_count;
    }

    if (result.place_event) {
        finishWalkTimer();
        state_.walking_step_count = 0;
        state_.walk_vram_flag = false;
        resetMovementTimer();
        return {true, MushaStepStatus::PlaceEvent, snapshot()};
    }

    return {false, MushaStepStatus::Normal, snapshot()};
}

} // namespace pm2
