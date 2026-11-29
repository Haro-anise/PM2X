#include "pm2/ui_focus.hpp"

#include <cstdlib>
#include <limits>
#include <tuple>

namespace pm2 {

const Pm2FocusTarget* find_focus_target(
    const std::vector<Pm2FocusTarget>& targets, int semantic_id) noexcept {
    const Pm2FocusTarget* best = nullptr;
    for (const auto& target : targets) {
        if (!target.enabled || target.semantic_id != semantic_id) continue;
        if (best == nullptr || target.source_order < best->source_order) {
            best = &target;
        }
    }
    return best;
}

const Pm2FocusTarget* next_spatial_focus_target(
    const std::vector<Pm2FocusTarget>& targets, int semantic_id,
    Pm2FocusDirection direction) noexcept {
    const Pm2FocusTarget* current = find_focus_target(targets, semantic_id);
    if (current == nullptr || !current->has_pointer_anchor()) return nullptr;

    const int current_x = current->bounds.center_x();
    const int current_y = current->bounds.center_y();
    const Pm2FocusTarget* best = nullptr;
    std::tuple<std::int64_t, std::int64_t, int> best_score{
        std::numeric_limits<std::int64_t>::max(),
        std::numeric_limits<std::int64_t>::max(),
        std::numeric_limits<int>::max()};

    for (const auto& candidate : targets) {
        if (!candidate.enabled || candidate.semantic_id == semantic_id ||
            !candidate.has_pointer_anchor()) {
            continue;
        }
        const auto dx = static_cast<std::int64_t>(candidate.bounds.center_x()) - current_x;
        const auto dy = static_cast<std::int64_t>(candidate.bounds.center_y()) - current_y;
        std::int64_t primary = 0;
        std::int64_t secondary = 0;
        switch (direction) {
        case Pm2FocusDirection::Up:
            if (dy >= 0) continue;
            primary = -dy;
            secondary = std::llabs(dx);
            break;
        case Pm2FocusDirection::Down:
            if (dy <= 0) continue;
            primary = dy;
            secondary = std::llabs(dx);
            break;
        case Pm2FocusDirection::Left:
            if (dx >= 0) continue;
            primary = -dx;
            secondary = std::llabs(dy);
            break;
        case Pm2FocusDirection::Right:
            if (dx <= 0) continue;
            primary = dx;
            secondary = std::llabs(dy);
            break;
        }

        const auto distance_squared = dx * dx + dy * dy;
        const auto score = std::make_tuple(
            secondary * 4096 + primary, distance_squared,
            candidate.source_order);
        if (score < best_score) {
            best_score = score;
            best = &candidate;
        }
    }
    return best;
}

const Pm2FocusTarget* hit_test_focus_target(
    const std::vector<Pm2FocusTarget>& targets, int x, int y) noexcept {
    const Pm2FocusTarget* best = nullptr;
    for (const auto& target : targets) {
        if (!target.enabled || !target.bounds.contains(x, y)) continue;
        if (best == nullptr || target.source_order < best->source_order) {
            best = &target;
        }
    }
    return best;
}

} // namespace pm2
