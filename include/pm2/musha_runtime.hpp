#pragma once

#include "pm2/musha_resources.hpp"
#include "pm2/musha_types.hpp"

#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

namespace pm2 {

struct MushaFieldState {
    bool active{};
    MushaMapId map{MushaMapId::E0};
    std::shared_ptr<const MushaMapResources> resources;
    int map_x{};
    int map_y{};
    int girl_x{};
    int girl_y{};
    std::uint8_t chip_bank_mask{};
    MushaDirection direction{MushaDirection::Front};
    std::uint8_t girl_animation_phase{};
    int pgrand{};
    int musx{};
    int musy{};
    int source_mode{};
    int shift_mode{};
    int fall_effect_length{};
    int camp_state{};
    bool camp_active{};
    MushaDirection camp_saved_direction{MushaDirection::Front};
    int daylight{};
    int guardian_star{};
    std::uint8_t map_mutation_flags{};
    std::array<std::uint8_t, 5> treasure_state{};
    bool girl_visible{true};
    bool map_switch_pending_relocation{};
    int active_effect{};
    int effect_step{};
    int effect_wait_ticks{};
    int walking_step_count{};
    int walk_sensitivity{};
    bool walk_vram_flag{};
    int original_dir_x{};
    int original_dir_y{};
    int day_budget{240};
    int night_budget{240};
    int remaining_time{}; // live VSYNC5
    int saved_remaining_time{}; // parent NOW_CHILD_PRO_TIME
    bool rpg_mode{};
};

class MushaRuntime {
public:
    void enter(MushaMapResources resources, const MushaInitParams& params);
    void leave() noexcept;
    void relocate(const MushaRelocate& request);
    void shift(const MushaShift& request);
    void begin_scripted_shift() noexcept;
    // VIEWMAP ANIME_COUNT_REPEAT during MAP_IN_SLCT, independent of movement.
    void repeat_selector_girl_animation() noexcept;
    void finish_scripted_shift(int count) noexcept;
    void set_direction(MushaDirection direction) noexcept;
    void set_fall_effect_length(int length);
    void set_camp_state(int camp);
    void set_daylight(int operation);
    void set_guardian_star(int value);
    void select_map(MushaMapId map, std::uint8_t chip_bank_mask,
                    const MushaResourceStore& resources);
    void apply_map_mutation(int operation);
    bool apply_field_effect(int effect, std::uint64_t host_tick);
    void set_time_budgets(int day_budget, int night_budget);
    void set_rpg_mode(bool enabled) noexcept;
    int remaining_time() const noexcept { return state_.saved_remaining_time; }
    void clear_remaining_time() noexcept;
    void advance_clock(std::uint64_t host_tick) noexcept;
    // Central TMINT owns the WORD decrement; avoid a second debit in adapter calls.
    void projectSourceTimers(std::uint16_t timer5, std::uint16_t timer8,
                             std::uint64_t sourceTick) noexcept {
        state_.remaining_time = timer5;
        timer8_ = timer8;
        if (state_.active_effect != 0) state_.effect_wait_ticks = timer8_;
        last_accounted_tick_ = sourceTick;
    }
    std::uint16_t timer8() const noexcept { return timer8_; }
    void setTimer8(std::uint16_t ticks) noexcept { timer8_ = ticks; }
    MushaAbiSnapshot abi_snapshot() const noexcept;
    bool walking() const noexcept { return walking_; }
    bool waitingForMovementInput() const noexcept { return movement_input_wait_; }
    void reload_resources(const MushaResourceStore& resources);
    void reload_map_data(const MushaResourceStore& resources);
    MushaStepResult step(const MushaStepRequest& request);
    const MushaFieldState& state() const noexcept { return state_; }
    bool active() const noexcept { return state_.active; }

private:
    struct FieldEffectStep {
        int wait_ticks{};
        int girl_dx{};
        int girl_dy{};
        bool hole_exit_x{};
        bool scroll_down{};
    };

    static void validate_position(const MushaMapDescriptor& descriptor,
                                  int map_x, int map_y,
                                  int girl_x, int girl_y);
    static std::vector<FieldEffectStep> build_effect_steps(int effect,
                                                           int fall_length);
    void begin_effect_step();
    void finish_field_effect() noexcept;
    void resetMovementTimer() noexcept;
    void finishWalkTimer() noexcept;

    MushaFieldState state_;
    bool walking_{};
    std::optional<std::uint64_t> last_accounted_tick_;
    std::uint16_t timer8_{};
    int pending_movement_x_{};
    int pending_movement_y_{};
    bool slip_active_{};
    bool movement_input_wait_{}; // MAP_MOVE_MOUSE, not MAP_MOVE_LOOP
    int last_direction_x_{1};
    int last_direction_y_{1};
    std::vector<FieldEffectStep> effect_steps_;
};

} // namespace pm2
