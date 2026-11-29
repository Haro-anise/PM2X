#pragma once

#include <cstdint>
#include <vector>

namespace pm2 {

struct Pm2FocusRect {
    int x = 0;
    int y = 0;
    int width = 0;
    int height = 0;

    bool valid() const noexcept { return width > 0 && height > 0; }
    int center_x() const noexcept { return x + width / 2; }
    int center_y() const noexcept { return y + height / 2; }
    bool contains(int px, int py) const noexcept {
        return valid() && px >= x && py >= y &&
               static_cast<std::int64_t>(px) <
                   static_cast<std::int64_t>(x) + width &&
               static_cast<std::int64_t>(py) <
                   static_cast<std::int64_t>(y) + height;
    }
};

enum class Pm2FocusDirection : std::uint8_t {
    Up,
    Down,
    Left,
    Right,
};

// A target carries source semantic identity and geometry. Rendering and input
// share this value; no UI label or measured font width defines its hitbox.
struct Pm2FocusTarget {
    int semantic_id = -1;
    Pm2FocusRect bounds{};
    bool enabled = true;
    int source_order = 0;

    bool has_pointer_anchor() const noexcept { return bounds.valid(); }
};

const Pm2FocusTarget* find_focus_target(
    const std::vector<Pm2FocusTarget>& targets, int semantic_id) noexcept;

const Pm2FocusTarget* next_spatial_focus_target(
    const std::vector<Pm2FocusTarget>& targets, int semantic_id,
    Pm2FocusDirection direction) noexcept;

const Pm2FocusTarget* hit_test_focus_target(
    const std::vector<Pm2FocusTarget>& targets, int x, int y) noexcept;

} // namespace pm2
