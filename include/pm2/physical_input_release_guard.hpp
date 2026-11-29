#pragma once

#include "pm2/host_screen_context.hpp"
#include "pm2/shell.hpp"

#include <cstdint>
#include <map>

namespace pm2 {

// One physical key/button press can outlive the host surface that consumed its
// DOWN event. Keep the original owner until the matching UP so a release (or a
// duplicate DOWN from another SDL path) cannot activate a newly exposed scene.
class PhysicalInputReleaseGuard final {
public:
    bool crossedContext(int token, bool down, HostScreenOwner owner,
                        std::uint64_t generation, SceneId scene) {
        const Owner current{owner, generation, scene};
        if (down) {
            const auto it = owners_.find(token);
            if (it == owners_.end()) {
                owners_.emplace(token, current);
                return false;
            }
            return crossed(it->second, current);
        }

        const auto it = owners_.find(token);
        if (it == owners_.end()) return false;
        const bool changed = crossed(it->second, current);
        owners_.erase(it);
        return changed;
    }

    void clear() noexcept { owners_.clear(); }

private:
    struct Owner {
        HostScreenOwner owner{HostScreenOwner::Shell};
        std::uint64_t generation{};
        SceneId scene{SceneId::Shell};
    };

    static bool crossed(const Owner& before, const Owner& after) noexcept {
        return before.owner != after.owner ||
               before.generation != after.generation ||
               before.scene != after.scene;
    }

    std::map<int, Owner> owners_;
};

} // namespace pm2
