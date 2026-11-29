#include "pm2/pc98_video_presenter.hpp"

#include "pm2/display_palette.hpp"

#include <algorithm>
#include <cstddef>
#include <vector>

namespace pm2 {

bool Pc98VideoPresenter::renderSourcePage(
    const RetailBackgroundState& page, const Pc98PaletteTable& palette,
    Image& output, std::string& error) {
    output = {};
    error.clear();
    constexpr int kWidth = 640;
    constexpr int kHeight = 400;
    constexpr std::size_t kPixelCount =
        static_cast<std::size_t>(kWidth) * kHeight;
    if (!page.active || page.width != kWidth || page.height != kHeight) {
        error = "PC-98 source page must be active and exactly 640x400";
        return false;
    }
    if (page.indexedPixels.size() != kPixelCount ||
        page.alpha.size() != kPixelCount) {
        error = "PC-98 source page pixels and coverage must contain 640x400 entries";
        return false;
    }
    if (!palette.active) {
        error = "PC-98 source page has no active selected source palette";
        return false;
    }
    for (const auto index : page.indexedPixels) {
        if (index > 15U) {
            error = "PC-98 source page contains a palette index outside 0..15";
            return false;
        }
    }

    output.width = kWidth;
    output.height = kHeight;
    output.pixels.resize(kPixelCount * 4U);
    for (std::size_t pixel = 0; pixel < kPixelCount; ++pixel) {
        const auto color = resolve_source_color(
            palette, page.indexedPixels[pixel]);
        const auto offset = pixel * 4U;
        output.pixels[offset] = color.r;
        output.pixels[offset + 1U] = color.g;
        output.pixels[offset + 2U] = color.b;
        output.pixels[offset + 3U] = page.alpha[pixel];
    }
    return true;
}

bool Pc98VideoPresenter::drawSourcePageAtOrigin(
    const RetailBackgroundState& page, const Pc98PaletteTable& palette,
    Image& frame, std::string& error) {
    if (!frame.valid()) {
        error = "PC-98 source page host canvas is invalid";
        return false;
    }

    Image source;
    if (!renderSourcePage(page, palette, source, error)) return false;
    const auto width = std::min(source.width, frame.width);
    const auto height = std::min(source.height, frame.height);
    for (std::size_t y = 0; y < height; ++y) {
        for (std::size_t x = 0; x < width; ++x) {
            const auto from = (y * source.width + x) * 4U;
            // The indexed display page is opaque VRAM. Alpha is retained by
            // renderSourcePage for compatibility, but cannot turn an indexed
            // page value (especially palette index 0) into transparency here.
            const auto to = (y * frame.width + x) * 4U;
            frame.pixels[to] = source.pixels[from];
            frame.pixels[to + 1U] = source.pixels[from + 1U];
            frame.pixels[to + 2U] = source.pixels[from + 2U];
            frame.pixels[to + 3U] = 255U;
        }
    }
    return true;
}

bool Pc98VideoPresenter::centerPc98RasterInHostCanvas(
    Image& frame, std::string& error) {
    error.clear();
    if (!frame.valid()) {
        error = "PC-98 host canvas is invalid";
        return false;
    }

    constexpr std::uint32_t kRasterWidth = 640U;
    constexpr std::uint32_t kRasterHeight = 400U;
    const auto visibleWidth = std::min(kRasterWidth, frame.width);
    const auto visibleHeight = std::min(kRasterHeight, frame.height);
    const auto left = (frame.width - visibleWidth) / 2U;
    const auto top = (frame.height - visibleHeight) / 2U;
    const auto rowBytes = static_cast<std::size_t>(visibleWidth) * 4U;
    std::vector<std::uint8_t> raster(
        rowBytes * static_cast<std::size_t>(visibleHeight));
    for (std::uint32_t y = 0; y < visibleHeight; ++y) {
        const auto source = static_cast<std::size_t>(y) * frame.width * 4U;
        const auto destination = static_cast<std::size_t>(y) * rowBytes;
        std::copy_n(frame.pixels.begin() + static_cast<std::ptrdiff_t>(source),
                    rowBytes,
                    raster.begin() + static_cast<std::ptrdiff_t>(destination));
    }

    std::fill(frame.pixels.begin(), frame.pixels.end(), 0U);
    for (std::size_t offset = 3U; offset < frame.pixels.size(); offset += 4U)
        frame.pixels[offset] = 255U;
    for (std::uint32_t y = 0; y < visibleHeight; ++y) {
        const auto source = static_cast<std::size_t>(y) * rowBytes;
        const auto destination =
            (static_cast<std::size_t>(top + y) * frame.width + left) * 4U;
        std::copy_n(raster.begin() + static_cast<std::ptrdiff_t>(source),
                    rowBytes,
                    frame.pixels.begin() +
                        static_cast<std::ptrdiff_t>(destination));
    }
    return true;
}

} // namespace pm2
