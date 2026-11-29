#pragma once

namespace pm2 {

struct HostRect {
    int x{};
    int y{};
    int width{};
    int height{};
};

// Host framebuffer geometry around the PC-98's 640x400 source display page.
struct Pc98HostLayout {
    int canvasWidth{640};
    int canvasHeight{480};

    [[nodiscard]] static constexpr Pc98HostLayout retail640x480() noexcept {
        return {};
    }
};

} // namespace pm2
