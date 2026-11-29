#pragma once

#include <utility>

namespace pm2 {

// The compositor reports the actual origin of source-coordinate input in the
// displayed host frame. Host modals use the identity mapping.
struct PresentationInputViewport {
    int x = 0;
    int y = 0;
    int width = 640;
    int height = 480;

    [[nodiscard]] std::pair<int, int> toSource(int hostX, int hostY) const noexcept {
        if (hostX < x || hostY < y || hostX - x >= width || hostY - y >= height)
            return {-1, -1};
        return {hostX - x, hostY - y};
    }
};

} // namespace pm2
