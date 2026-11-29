#pragma once

#include "pm2/host_clock.hpp"
#include "pm2/host_screen_context.hpp"
#include "pm2/host_wait.hpp"

namespace pm2 {

[[nodiscard]] inline bool shouldAdvanceRetail(const HostScreenContext& context,
                                               const HostWaitState& wait) noexcept {
    return context.ownsRetailRuntime() && wait.active();
}

inline void syncHostClockModalAt(HostClock& clock,
                                 const HostScreenContext& context,
                                 HostClock::TimePoint now) noexcept {
    if (context.owner() == HostScreenOwner::Modal && !context.ownsRetailRuntime()) clock.pauseAt(now);
    else clock.resumeAt(now);
}

inline void syncHostClockModal(HostClock& clock,
                               const HostScreenContext& context) noexcept {
    if (context.owner() == HostScreenOwner::Modal && !context.ownsRetailRuntime()) clock.pause();
    else clock.resume();
}

} // namespace pm2
