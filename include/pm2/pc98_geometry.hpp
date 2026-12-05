#pragma once

// Source-unit-preserving PC-98 geometry contract.
namespace pm2::pc98geom {

struct GraphByteX { int value; };
struct ScanlineY { int value; };
struct PixelX { int value; };
struct PixelY { int value; };
struct PixelWidth { int value; };
struct PixelHeight { int value; };

struct GraphPoint { GraphByteX x; ScanlineY y; };
struct PixelPoint { PixelX x; PixelY y; };
struct PixelRect {
    PixelX x;
    PixelY y;
    PixelWidth width;
    PixelHeight height;
    constexpr bool valid() const noexcept { return width.value > 0 && height.value > 0; }
};
struct InclusiveGraphBounds { GraphByteX left; ScanlineY top; GraphByteX right; ScanlineY bottom; };
struct InclusivePixelBounds { PixelX left; PixelY top; PixelX right; PixelY bottom; };
struct HostCanvasPoint { int x; int y; };
struct HostCanvasRect { int x; int y; int width; int height; };
inline constexpr int sourcePlaneWidth = 640;
inline constexpr int sourcePlaneHeight = 400;
inline constexpr int hostCanvasWidth = 640;
inline constexpr int hostCanvasHeight = 480;
inline constexpr int pixelsPerGraphByte = 8;
[[nodiscard]] constexpr PixelX pixelX(GraphByteX x) noexcept {
    return {x.value * pixelsPerGraphByte};
}
[[nodiscard]] constexpr PixelPoint sourcePixel(GraphPoint p) noexcept {
    return {pixelX(p.x), PixelY{p.y.value}};
}
[[nodiscard]] constexpr HostCanvasPoint canvas(PixelPoint p) noexcept {
    // Source active plane is at (0,0); no implicit +40 or ×2 projection.
    return {p.x.value, p.y.value};
}
[[nodiscard]] constexpr HostCanvasRect canvas(PixelRect r) noexcept {
    return {r.x.value, r.y.value, r.width.value, r.height.value};
}
[[nodiscard]] constexpr bool valid(HostCanvasRect r) noexcept {
    return r.width > 0 && r.height > 0 && r.x >= 0 && r.y >= 0 &&
           r.x + r.width <= hostCanvasWidth &&
           r.y + r.height <= hostCanvasHeight;
}
[[nodiscard]] constexpr bool validPc98Source(PixelRect r) noexcept {
    return r.valid() && r.x.value >= 0 && r.y.value >= 0 &&
           r.x.value + r.width.value <= sourcePlaneWidth &&
           r.y.value + r.height.value <= sourcePlaneHeight;
}

[[nodiscard]] constexpr PixelRect halfOpen(InclusiveGraphBounds b) noexcept {
    if (b.right.value < b.left.value || b.bottom.value < b.top.value)
        return {{0}, {0}, {0}, {0}};
    return {pixelX(b.left), {b.top.value},
            {(b.right.value - b.left.value + 1) * pixelsPerGraphByte},
            {b.bottom.value - b.top.value + 1}};
}
[[nodiscard]] constexpr PixelRect halfOpen(InclusivePixelBounds b) noexcept {
    if (b.right.value < b.left.value || b.bottom.value < b.top.value)
        return {{0}, {0}, {0}, {0}};
    return {b.left, b.top,
            {b.right.value - b.left.value + 1},
            {b.bottom.value - b.top.value + 1}};
}

// No overload exists to turn PixelX back into another GraphByteX conversion;
// this prevents accidental duplicate ×8 at a typed call site.
// Resource atlas offsets require explicit anchoring.
} // namespace pm2::pc98geom
