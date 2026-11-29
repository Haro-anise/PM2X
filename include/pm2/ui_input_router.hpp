#pragma once

#include "pm2/ui_layout_snapshot.hpp"

#include <optional>

namespace pm2 {

// Stateful focus selection over one immutable snapshot. Keyboard/controller
// navigation and pointer hit-testing resolve to the same target semantic ID;
// activation is performed by the existing RetailSession semantic adapter.
class Pm2UiInputRouter {
public:
    void reset() noexcept { focused_semantic_id_ = -1; }

    [[nodiscard]] int focusedSemanticId() const noexcept {
        return focused_semantic_id_;
    }

    bool focusTarget(const Pm2UiLayoutSnapshot& snapshot,
                     int semantic_id) noexcept;
    bool moveFocus(const Pm2UiLayoutSnapshot& snapshot,
                   Pm2FocusDirection direction) noexcept;
    bool focusPointer(const Pm2UiLayoutSnapshot& snapshot, int logical_x,
                      int logical_y) noexcept;

    [[nodiscard]] std::optional<int> activateFocused(
        const Pm2UiLayoutSnapshot& snapshot) const noexcept;
    [[nodiscard]] std::optional<int> activatePointer(
        const Pm2UiLayoutSnapshot& snapshot, int logical_x,
        int logical_y) noexcept;

private:
    int focused_semantic_id_{-1};
};

} // namespace pm2
