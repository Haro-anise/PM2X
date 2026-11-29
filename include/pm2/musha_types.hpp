#pragma once

#include <cstdint>
#include <array>
#include <functional>
#include <optional>
#include <utility>

namespace pm2 {

enum class MushaMapId : std::uint8_t {
    E0 = 1,
    W0 = 2,
    S0 = 3,
    N1 = 4,
    N2 = 5,
    N3 = 6,
};

enum class MushaDirection : std::uint8_t {
    Front = 0,
    Back = 1,
    Left = 2,
    Right = 3,
};

struct MushaInitParams {
    MushaMapId map{MushaMapId::E0};
    int map_x{};
    int map_y{};
    int girl_x{};
    int girl_y{};
    std::uint8_t chip_bank_mask{};
};

struct MushaRelocate {
    int map_x{};
    int map_y{};
    int girl_x{};
    int girl_y{};
    int source_mode{};
};

struct MushaShift {
    int map_dx{};
    int map_dy{};
    int girl_dx{};
    int girl_dy{};
    int count{};
};

struct MushaAbiSnapshot {
    int pxx{};
    int pyy_base{};
    int pdir{};
    int pgrand{};
    int musx{};
    int musy{};
    int original_dir_x{};
    int original_dir_y{};
};

struct MushaInputFrame {
    bool up{};
    bool down{};
    bool left{};
    bool right{};
    bool confirm{};
    bool back{};
    // WIDDIRSL keyboard matrix can return signed sums of two keys per axis.
    // Semantic controller/touch inputs retain their original unit deltas.
    std::optional<int> source_dx;
    std::optional<int> source_dy;
};

enum class MushaStepStatus : std::uint8_t {
    Normal = 0,
    PlaceEvent = 1,
    TimeExhausted = 2,
    Camp = 3,
    PickupOrSpecial = 4,
};

struct MushaStepRequest {
    int source_mode{};
    std::uint64_t host_tick{};
    std::optional<MushaInputFrame> input;
    int walk_sensitivity{};
    std::function<int()> walk_event_roll;

    MushaStepRequest() = default;
    MushaStepRequest(int mode, std::uint64_t tick,
                     std::optional<MushaInputFrame> nextInput,
                     int sensitivity = 0,
                     std::function<int()> randomRoll = {})
        : source_mode(mode), host_tick(tick), input(std::move(nextInput)),
          walk_sensitivity(sensitivity),
          walk_event_roll(std::move(randomRoll)) {}
};

struct MushaStepResult {
    bool complete{};
    MushaStepStatus status{MushaStepStatus::Normal};
    MushaAbiSnapshot abi;
};

} // namespace pm2
