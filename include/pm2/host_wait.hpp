#pragma once

#include "pm2/game_state_view.hpp"

#include <cstdint>

namespace pm2 {

struct HostWaitState {
    PendingHostWaitKind kind{PendingHostWaitKind::None};
    std::uint64_t generation{};
    std::uint64_t startTick{};
    std::uint64_t requiredTicks{};
    bool acknowledged{};

    [[nodiscard]] bool active() const noexcept {
        return kind != PendingHostWaitKind::None;
    }

    void clear() noexcept {
        kind = PendingHostWaitKind::None;
        generation = 0;
        startTick = 0;
        requiredTicks = 0;
        acknowledged = false;
    }

    [[nodiscard]] bool ready(std::uint64_t hostTick,
                             std::uint64_t currentGeneration) const noexcept {
        if (!active() || generation != currentGeneration) return false;
        if (acknowledged) return true;
        if (kind == PendingHostWaitKind::UserAck) return acknowledged;
        if (hostTick < startTick) return false;
        return hostTick - startTick >= requiredTicks;
    }

    bool consumeReady(std::uint64_t hostTick,
                      std::uint64_t currentGeneration) noexcept {
        if (!ready(hostTick, currentGeneration)) return false;
        clear();
        return true;
    }

    bool acknowledge(std::uint64_t currentGeneration) noexcept {
        if (kind != PendingHostWaitKind::UserAck ||
            generation != currentGeneration) {
            return false;
        }
        acknowledged = true;
        return true;
    }

    bool interrupt(std::uint64_t currentGeneration) noexcept {
        if (!active() || generation != currentGeneration) return false;
        acknowledged = true;
        return true;
    }
};

} // namespace pm2
