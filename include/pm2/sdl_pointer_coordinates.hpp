#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace pm2 {

struct Pm2WindowViewport {
    int x = 0;
    int y = 0;
    int width = 0;
    int height = 0;
};

struct Pm2PointerCoordinates {
    int x = 0;
    int y = 0;
    bool inside_viewport = false;
    bool viewport_valid = false;
};

// Convert SDL window-space coordinates from the renderer's content viewport
// to the canonical 640x480 logical surface. Coordinates are clamped for safe
// display/focus state; callers must honor inside_viewport before activation.
inline Pm2PointerCoordinates sdl_pointer_to_logical_640x480(
    int pointer_x, int pointer_y, const Pm2WindowViewport& viewport) noexcept {
    if (viewport.width <= 0 || viewport.height <= 0) return {};

    const auto relative_x = static_cast<std::int64_t>(pointer_x) - viewport.x;
    const auto relative_y = static_cast<std::int64_t>(pointer_y) - viewport.y;
    const bool inside = relative_x >= 0 && relative_y >= 0 &&
                        relative_x < viewport.width &&
                        relative_y < viewport.height;
    const auto logical_x = relative_x * 640 / viewport.width;
    const auto logical_y = relative_y * 480 / viewport.height;
    return {
        static_cast<int>(std::clamp<std::int64_t>(logical_x, 0, 639)),
        static_cast<int>(std::clamp<std::int64_t>(logical_y, 0, 479)),
        inside,
        true,
    };
}

// SDL_RenderSetLogicalSize converts mouse events to the renderer's logical
// coordinate space. Validate those event coordinates without applying the
// window-to-logical scaling a second time.
inline Pm2PointerCoordinates sdl_logical_event_to_640x480(
    int pointer_x, int pointer_y) noexcept {
    return sdl_pointer_to_logical_640x480(
        pointer_x, pointer_y, {0, 0, 640, 480});
}

// SDL reports finger coordinates normalized to the event's window dimensions.
// Convert them through the same logical viewport projection as pointer input.
inline Pm2PointerCoordinates sdl_touch_to_logical_640x480(
    float normalized_x, float normalized_y,
    const Pm2WindowViewport& viewport) noexcept {
    if (viewport.width <= 0 || viewport.height <= 0) return {};
    if (!std::isfinite(normalized_x) || !std::isfinite(normalized_y))
        return {0, 0, false, true};

    const bool inside = normalized_x >= 0.0F && normalized_y >= 0.0F &&
                        normalized_x < 1.0F && normalized_y < 1.0F;
    if (!inside) return {0, 0, false, true};

    const auto pointer_x = static_cast<int>(normalized_x * viewport.width);
    const auto pointer_y = static_cast<int>(normalized_y * viewport.height);
    auto logical = sdl_pointer_to_logical_640x480(
        pointer_x, pointer_y, viewport);
    logical.inside_viewport = true;
    return logical;
}

} // namespace pm2
