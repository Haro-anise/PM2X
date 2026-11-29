#pragma once
#include <cstdint>

namespace pm2 {

enum class SceneId : std::uint16_t {
    Shell = 2,
    MainRoom = 44,
    RetailBoot = 0x8004,
    RetailDialog = 0x8005,
    MushaField = 0x8006,
    RetailLoad = 0x8007,
    MushaBattle = 0x8008,
    Quit = 0xFFFF,
};

enum class ShellAction : std::uint8_t {
    Up, Down, Left, Right, PageUp, PageDown, Confirm, Back
};

inline constexpr int kNoUiFocusSemanticId = -1;

struct ShellState {
    SceneId scene{SceneId::RetailBoot};
    int ui_focus_semantic_id{kNoUiFocusSemanticId};
    bool running{true};
};

void handle_action(ShellState& state, ShellAction action) noexcept;

} // namespace pm2
