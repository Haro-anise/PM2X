#pragma once

#include "pm2/pc98_video_state.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace pm2 {

struct Pt1Part;

// X coordinates in the source graphics API are not interchangeable. A
// graphics byte contains eight horizontal dots; conversion happens only at
// the surface boundary.
struct Pc98ByteX {
    std::uint32_t value{};
};

struct Pc98PixelX {
    std::uint32_t value{};
};

struct Pc98ByteRect {
    Pc98ByteX x;
    std::uint32_t y{};
    std::uint32_t widthBytes{};
    std::uint32_t height{};
};

struct Pc98PixelRect {
    Pc98PixelX x;
    std::uint32_t y{};
    std::uint32_t width{};
    std::uint32_t height{};
};

Pc98PixelRect toPixelRect(Pc98ByteRect rect);

// CPU reference storage for PC-98 colour indices. Each pixel is stored as a
// byte whose low four bits are the source palette index. The row-major host
// array is not a copy of the planar VRAM layout.
class Pc98IndexedSurface {
public:
    Pc98IndexedSurface(std::string id, std::uint32_t width,
                       std::uint32_t height);
    Pc98IndexedSurface(std::string id, std::uint32_t width,
                       std::uint32_t height,
                       std::array<VideoRamView, 4> backingPlanes);

    const std::string& id() const noexcept { return id_; }
    std::uint32_t width() const noexcept { return width_; }
    std::uint32_t height() const noexcept { return height_; }
    std::uint32_t stridePixels() const noexcept { return width_; }
    const std::vector<std::uint8_t>& pixels() const;

    // Replace the complete indexed surface from a row-major staging buffer.
    // On RAM-backed ARA pages this encodes groups of eight pixels to four
    // real PC-98 plane bytes, writing only bytes whose values actually differ.
    // Source rows may have a wider pitch (WWANIME's 640-pixel staging view).
    // This has the same final VRAM state as per-pixel setPixel, including for
    // overlapping source/destination operations already applied by the caller.
    void replaceFromRowMajor(std::span<const std::uint8_t> source,
                             std::size_t sourceStride);

    void clear(std::uint8_t colorIndex);
    void setPixel(Pc98PixelX x, std::uint32_t y, std::uint8_t colorIndex);
    std::uint8_t pixelAt(Pc98PixelX x, std::uint32_t y) const;

    // Implements the opaque normal-PUT primitive. Input is a row-major
    // indexed image, while its destination X is the source byte coordinate.
    // Out-of-bounds writes are rejected pending a source-specific clip/wrap
    // contract; this does not define arbitrary original VRAM edge behavior.
    void putOpaque(std::span<const std::uint8_t> rowMajorPixels,
                   std::uint32_t sourceWidth, std::uint32_t sourceHeight,
                   Pc98ByteX destinationX, std::uint32_t destinationY);

    // Original planar part operations. Plane bits 0..3 name source/destination
    // planes; bits outside that range are invalid. PT1 payloads are column-
    // major within each plane and plane-major across the four planes.
    void putPlanar(const Pt1Part& image, Pc98ByteX destinationX,
                   std::uint32_t destinationY, std::uint8_t planeSelection);
    void putOrPlanar(const Pt1Part& image, Pc98ByteX destinationX,
                     std::uint32_t destinationY,
                     std::uint8_t planeSelection);
    // Implements the original OR2 path, which reuses the first source plane
    // for each selected destination plane.
    void putOrSinglePlane(const Pt1Part& image, Pc98ByteX destinationX,
                          std::uint32_t destinationY,
                          std::uint8_t planeSelection);

    // Applies an attr3 mask as an AND-only operation. The ordinary RAM path
    // uses the first mask plane for each selected destination plane; it is
    // intentionally separate from any following OR image operation.
    void applyPt1Mask(const Pt1Part& mask, Pc98ByteX destinationX,
                      std::uint32_t destinationY,
                      std::uint8_t planeSelection);

private:
    std::size_t offset(Pc98PixelX x, std::uint32_t y) const;
    static void validateColor(std::uint8_t colorIndex);

    std::string id_;
    std::uint32_t width_{};
    std::uint32_t height_{};
    mutable std::vector<std::uint8_t> pixels_;
    std::optional<std::array<VideoRamView, 4>> backingPlanes_;
};

// The two hardware pages have independent display and write selectors.
// Named virtual surfaces are separate allocations and never alias either
// hardware page by numeric page index.
class Pc98SurfaceSet {
public:
    static constexpr std::uint32_t kHardwareWidth = 640;
    static constexpr std::uint32_t kHardwareHeight = 400;

    Pc98SurfaceSet();

    std::uint8_t displayPage() const noexcept { return displayPage_; }
    std::uint8_t writePage() const noexcept { return writePage_; }
    void selectDisplayPage(std::uint8_t page);
    void selectWritePage(std::uint8_t page);

    Pc98IndexedSurface& hardwarePage(std::uint8_t page);
    const Pc98IndexedSurface& hardwarePage(std::uint8_t page) const;
    Pc98IndexedSurface& displaySurface();
    const Pc98IndexedSurface& displaySurface() const;
    Pc98IndexedSurface& writeSurface();
    const Pc98IndexedSurface& writeSurface() const;

    Pc98IndexedSurface& createVirtual(std::string id, std::uint32_t width,
                                      std::uint32_t height);
    Pc98IndexedSurface& createVirtualAra(Pc98VideoState& video, std::string id,
                                         std::uint32_t width,
                                         std::uint32_t height, Pc98Ara ara);
    Pc98IndexedSurface& virtualSurface(const std::string& id);
    const Pc98IndexedSurface& virtualSurface(const std::string& id) const;

private:
    static std::size_t hardwareIndex(std::uint8_t page);

    std::array<Pc98IndexedSurface, 2> hardwarePages_;
    std::map<std::string, Pc98IndexedSurface> virtualSurfaces_;
    std::uint8_t displayPage_{};
    std::uint8_t writePage_{};
};

} // namespace pm2
