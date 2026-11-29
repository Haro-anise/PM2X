#pragma once

#include "pm2/musha_resources.hpp"
#include "pm2/musha_runtime.hpp"

namespace pm2 {

struct MushaCollisionResult {
    bool passable{};
    bool place_event{};
    int delta_x{};
    int delta_y{};
    int pgrand{};
    MushaDirection direction{MushaDirection::Front};
};

class MushaCollision {
public:
    MushaCollisionResult evaluate(const MushaMapResources& resources,
                                  const MushaFieldState& state,
                                  int requested_dx,
                                  int requested_dy,
                                  int last_direction_x = 1,
                                  int last_direction_y = 1,
                                  bool adjust_blocked_direction = true) const;
};

} // namespace pm2
