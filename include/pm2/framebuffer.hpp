#pragma once

#include <cstdint>
#include <cstddef>
#include <vector>

namespace pm2 {

// The renderer owns a CPU-side RGBA framebuffer. Platform backends only
// upload this surface and scale it to the window.
struct Image {
    std::uint32_t width{};
    std::uint32_t height{};
    std::vector<std::uint8_t> pixels;

    [[nodiscard]] bool valid() const noexcept {
        return width != 0 && height != 0 &&
               pixels.size() == static_cast<std::size_t>(width) * height * 4U;
    }
};

} // namespace pm2
