#include "pm2/ui_input_router.hpp"

#include "pm2/ui_focus.hpp"

#include <algorithm>

namespace pm2 {

bool Pm2UiInputRouter::focusTarget(const Pm2UiLayoutSnapshot& snapshot,
                                   int semantic_id) noexcept {
    const auto* target = find_focus_target(snapshot.focus_targets, semantic_id);
    if (target == nullptr || !target->enabled) return false;
    focused_semantic_id_ = target->semantic_id;
    return true;
}

bool Pm2UiInputRouter::moveFocus(const Pm2UiLayoutSnapshot& snapshot,
                                 Pm2FocusDirection direction) noexcept {
    const auto* current = find_focus_target(snapshot.focus_targets,
                                            focused_semantic_id_);
    if (current == nullptr || !current->enabled) {
        const auto first = std::min_element(
            snapshot.focus_targets.begin(), snapshot.focus_targets.end(),
            [](const auto& left, const auto& right) {
                if (left.enabled != right.enabled) return left.enabled;
                return left.source_order < right.source_order;
            });
        if (first == snapshot.focus_targets.end() || !first->enabled) {
            focused_semantic_id_ = -1;
            return false;
        }
        focused_semantic_id_ = first->semantic_id;
        return true;
    } else {
        current = next_spatial_focus_target(snapshot.focus_targets,
                                            current->semantic_id, direction);
    }
    if (current == nullptr) return false;
    focused_semantic_id_ = current->semantic_id;
    return true;
}

bool Pm2UiInputRouter::focusPointer(const Pm2UiLayoutSnapshot& snapshot,
                                    int logical_x, int logical_y) noexcept {
    const auto* target = hit_test_focus_target(snapshot.focus_targets,
                                               logical_x, logical_y);
    focused_semantic_id_ = target != nullptr ? target->semantic_id : -1;
    return target != nullptr;
}

std::optional<int> Pm2UiInputRouter::activateFocused(
    const Pm2UiLayoutSnapshot& snapshot) const noexcept {
    const auto* target = find_focus_target(snapshot.focus_targets,
                                           focused_semantic_id_);
    if (target == nullptr || !target->enabled) return std::nullopt;
    return target->semantic_id;
}

std::optional<int> Pm2UiInputRouter::activatePointer(
    const Pm2UiLayoutSnapshot& snapshot, int logical_x,
    int logical_y) noexcept {
    if (!focusPointer(snapshot, logical_x, logical_y)) return std::nullopt;
    return activateFocused(snapshot);
}

} // namespace pm2
