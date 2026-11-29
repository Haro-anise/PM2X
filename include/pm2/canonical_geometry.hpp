#pragma once

namespace pm2 {

struct Pm2Gp32Point {
    int x{};
    int y{};
    constexpr bool operator==(const Pm2Gp32Point&) const = default;
};

struct Pm2Gp32Rect {
    int x{};
    int y{};
    int width{};
    int height{};
    constexpr bool operator==(const Pm2Gp32Rect&) const = default;
};

struct Pm2Pc98GraphPoint {
    int xBytes{};
    int yScanline{};
    constexpr bool operator==(const Pm2Pc98GraphPoint&) const = default;
};

struct Pm2Pc98GraphRect {
    int xBytes{};
    int yScanline{};
    int widthBytes{};
    int heightScanlines{};
    constexpr bool operator==(const Pm2Pc98GraphRect&) const = default;
};

struct Pm2ResourceRect {
    int x{};
    int y{};
    int width{};
    int height{};
    constexpr bool operator==(const Pm2ResourceRect&) const = default;
};

struct Pm2CanonicalPoint {
    int x{};
    int y{};
    constexpr bool operator==(const Pm2CanonicalPoint&) const = default;
};

struct Pm2CanonicalRect {
    int x{};
    int y{};
    int width{};
    int height{};

    constexpr bool valid() const noexcept { return width > 0 && height > 0; }
    constexpr bool contains(int px, int py) const noexcept {
        return valid() && px >= x && py >= y && px < x + width &&
               py < y + height;
    }
    constexpr bool operator==(const Pm2CanonicalRect&) const = default;
};

struct Pm2CanonicalScreenLayout {
    int width{};
    int height{};
    int pc98GraphicsPlaneHeight{};
    constexpr bool operator==(const Pm2CanonicalScreenLayout&) const = default;
};

struct Pm2CanonicalGeometry {
    inline static constexpr int canvasWidth = 640;
    inline static constexpr int canvasHeight = 480;
    inline static constexpr int gp32LogicalWidth = 320;
    inline static constexpr int gp32LogicalHeight = 240;
    inline static constexpr int pc98GraphicsPlaneWidth = 640;
    inline static constexpr int pc98GraphicsPlaneHeight = 400;
    inline static constexpr int pc98GraphBytePixelWidth = 8;
    inline static constexpr Pm2CanonicalScreenLayout screen{
        canvasWidth, canvasHeight, pc98GraphicsPlaneHeight};

    [[nodiscard]] static constexpr Pm2CanonicalPoint fromGp32(
        Pm2Gp32Point point) noexcept {
        return {point.x * 2, point.y * 2};
    }

    [[nodiscard]] static constexpr Pm2CanonicalRect fromGp32(
        Pm2Gp32Rect rect) noexcept {
        return {rect.x * 2, rect.y * 2, rect.width * 2, rect.height * 2};
    }

    [[nodiscard]] static constexpr Pm2CanonicalPoint fromPc98Graph(
        Pm2Pc98GraphPoint point) noexcept {
        return {point.xBytes * pc98GraphBytePixelWidth, point.yScanline};
    }

    [[nodiscard]] static constexpr Pm2CanonicalRect fromPc98GraphRect(
        Pm2Pc98GraphRect rect) noexcept {
        return {rect.xBytes * pc98GraphBytePixelWidth, rect.yScanline,
                rect.widthBytes * pc98GraphBytePixelWidth,
                rect.heightScanlines};
    }

    // WID mouse tables commonly store inclusive source endpoints. Convert
    // once to the host's half-open rectangle convention for draw/focus/input.
    [[nodiscard]] static constexpr Pm2CanonicalRect fromPc98InclusiveBounds(
        int leftByte, int topScanline, int rightByte,
        int bottomScanline) noexcept {
        if (rightByte < leftByte || bottomScanline < topScanline) return {};
        return {(leftByte * pc98GraphBytePixelWidth), topScanline,
                (rightByte - leftByte + 1) * pc98GraphBytePixelWidth,
                bottomScanline - topScanline + 1};
    }

    // Resource atlas coordinates belong to their own source plane and are
    // never implicitly scaled with GP32 logical destinations.
    [[nodiscard]] static constexpr Pm2ResourceRect resourceRect(
        Pm2ResourceRect rect) noexcept {
        return rect;
    }
};

} // namespace pm2
