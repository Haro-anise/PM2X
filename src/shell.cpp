#include "pm2/shell.hpp"

namespace pm2 {

void handle_action(ShellState& state, ShellAction action) noexcept {
    if (!state.running) return;
    if (state.scene == SceneId::Shell && action == ShellAction::Back) {
        state.scene = SceneId::Quit;
        state.running = false;
    }
}

} // namespace pm2
