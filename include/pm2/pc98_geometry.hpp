#pragma once

// Source-unit-preserving PC-98 geometry contract. GP32 coordinates are kept
// as separately documented secondary geometry for the other port.
#include <optional>
#include <string_view>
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
struct Gp32LogicalPoint { int x; int y; };
struct Gp32LogicalRect { int x; int y; int width; int height; };

// Different source coordinate spaces must never silently become interchangeable.
// "PortSpecific" permits an independently documented GP32-only UI element,
enum class Gp32SemanticEvidence { Unverified, SameFunctionalElement, PortSpecific };
enum class GeometryAuthority { Pc98Primary, Gp32X2Secondary };
struct Gp32Candidate {
    Gp32LogicalRect logical;
    Gp32SemanticEvidence semanticEvidence;
    std::string_view semanticId;
    std::string_view evidenceId;
};
struct GeometryCandidates {
    std::string_view requestedSemanticId;
    std::optional<PixelRect> pc98;
    std::optional<Gp32Candidate> gp32;
};
struct ResolvedGeometry {
    HostCanvasRect rect;
    GeometryAuthority authority;
};

inline constexpr int sourcePlaneWidth = 640;
inline constexpr int sourcePlaneHeight = 400;
inline constexpr int hostCanvasWidth = 640;
inline constexpr int hostCanvasHeight = 480;
inline constexpr int pixelsPerGraphByte = 8;
inline constexpr int gp32LogicalWidth = 320;
inline constexpr int gp32LogicalHeight = 240;
inline constexpr int gp32OutputScale = 2;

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
[[nodiscard]] constexpr HostCanvasPoint gp32X2(Gp32LogicalPoint p) noexcept {
    return {p.x * gp32OutputScale, p.y * gp32OutputScale};
}
[[nodiscard]] constexpr HostCanvasRect gp32X2(Gp32LogicalRect r) noexcept {
    return {r.x * gp32OutputScale, r.y * gp32OutputScale,
            r.width * gp32OutputScale, r.height * gp32OutputScale};
}
[[nodiscard]] constexpr bool valid(Gp32LogicalRect r) noexcept {
    return r.x >= 0 && r.y >= 0 && r.width > 0 && r.height > 0 &&
           r.x + r.width <= gp32LogicalWidth &&
           r.y + r.height <= gp32LogicalHeight;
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

// Resolve a *single independently matched semantic element*. A GP32 row is
// promoted only with positive evidence and a nonempty source reference.
// Invalid or unmatched candidates fail closed instead of falling through to
// unrelated coordinates.
[[nodiscard]] constexpr std::optional<ResolvedGeometry> resolveGeometry(
    GeometryCandidates c) noexcept {
    if (c.pc98) {
        if (!validPc98Source(*c.pc98)) return std::nullopt;
        return ResolvedGeometry{canvas(*c.pc98), GeometryAuthority::Pc98Primary};
    }
    if (c.gp32 && c.gp32->semanticEvidence != Gp32SemanticEvidence::Unverified &&
        !c.requestedSemanticId.empty() &&
        c.requestedSemanticId == c.gp32->semanticId &&
        !c.gp32->evidenceId.empty()) {
        if (!valid(c.gp32->logical)) return std::nullopt;
        return ResolvedGeometry{gp32X2(c.gp32->logical),
                                GeometryAuthority::Gp32X2Secondary};
    }
    return std::nullopt;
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
