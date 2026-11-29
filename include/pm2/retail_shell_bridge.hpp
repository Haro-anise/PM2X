#pragma once

#include "pm2/retail_session.hpp"
#include "pm2/shell.hpp"
#include "pm2/ui_layout_snapshot.hpp"

#include <filesystem>

namespace pm2 {

SceneId scene_for_retail_view(const PM2GameStateView& view) noexcept;
HostScreenOwner host_owner_for_scene(SceneId scene) noexcept;
SceneId scene_for_host_context(const ShellState& shell, const HostScreenContext& context) noexcept;
void sync_shell_to_retail(ShellState& shell, const PM2GameStateView& view,
                          const HostScreenContext& context);
bool start_retail_from_title(ShellState& shell, RetailSession& retail,
                             std::uint64_t hostTick);
bool start_retail_new_game(ShellState& shell, RetailSession& retail);
bool start_retail_new_game(ShellState& shell, RetailSession& retail, std::uint64_t hostTick);
bool start_retail_load_game(ShellState& shell, RetailSession& retail);
bool start_retail_load_game(ShellState& shell, RetailSession& retail, std::uint64_t hostTick);
bool submit_retail_main_command(ShellState& shell, RetailSession& retail);
bool submit_retail_main_command(ShellState& shell, RetailSession& retail, std::uint64_t hostTick);
bool submit_retail_dialog(ShellState& shell, RetailSession& retail, int selection);
bool submit_retail_dialog(ShellState& shell, RetailSession& retail, int selection, std::uint64_t hostTick);
bool activate_retail_ui_target(ShellState& shell, RetailSession& retail,
                              const Pm2UiLayoutSnapshot& snapshot,
                              int semanticId);
bool activate_retail_ui_target(ShellState& shell, RetailSession& retail,
                              const Pm2UiLayoutSnapshot& snapshot,
                              int semanticId, std::uint64_t hostTick);
bool activate_retail_ui_target(ShellState& shell, RetailSession& retail,
                              int semanticId, std::uint64_t hostTick);
bool activate_retail_ui_target_at(ShellState& shell, RetailSession& retail,
                                  int logicalX, int logicalY,
                                  std::uint64_t hostTick);
// Dispatch actions through the active shared source target owner. These return
// true when that owner consumes the action, including non-activating input.
bool route_retail_ui_action(ShellState& shell, RetailSession& retail,
                            ShellAction action, std::uint64_t hostTick);
bool route_retail_ui_pointer_at(ShellState& shell, RetailSession& retail,
                                int logicalX, int logicalY,
                                std::uint64_t hostTick);
bool focus_retail_ui_pointer_at(ShellState& shell, RetailSession& retail,
                                int logicalX, int logicalY,
                                std::uint64_t hostTick = 0);
bool move_retail_ui_focus(ShellState& shell, RetailSession& retail,
                          Pm2FocusDirection direction);
bool normalize_retail_ui_focus(ShellState& shell, RetailSession& retail);
bool submit_retail_battle_action(ShellState& shell, RetailSession& retail,
                                 ShellAction action, std::uint64_t hostTick);
bool dismiss_empty_battle_modal_on_back(RetailSession& retail,
                                        ShellAction action) noexcept;
bool submit_retail_musha_action(ShellState& shell, RetailSession& retail,
                                ShellAction action, std::uint64_t hostTick);
} // namespace pm2
