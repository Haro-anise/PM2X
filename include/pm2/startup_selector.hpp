#pragma once
#include "pm2/game_state_view.hpp"
namespace pm2 {
inline Pc98StartupSelectorKind pc98StartupSelectorKind(const PM2GameStateView& view) noexcept {
    return view.startupSelector;
}
inline bool sourceMidiSelectorPending(const PM2GameStateView& view) noexcept {
    return view.startupSelector == Pc98StartupSelectorKind::Audio;
}
inline bool sourceDisplaySelectorPending(const PM2GameStateView& view) noexcept {
    return view.startupSelector == Pc98StartupSelectorKind::Display;
}
inline bool sourceTitleSelectorPending(const PM2GameStateView& view) noexcept {
    return view.initialTitleSelector;
}
} // namespace pm2
