#include "pm2/pc98_indexed_surface.hpp"

#include "pm2/error.hpp"
#include "pm2/pt1.hpp"

#include <algorithm>
#include <limits>
#include <utility>

namespace pm2 {
namespace {

std::size_t checkedArea(std::uint32_t width, std::uint32_t height,
                        const std::string& id) {
    if (width == 0 || height == 0) {
        throw Error("PC-98 indexed surface has zero dimensions: " + id);
    }
    const auto wideWidth = static_cast<std::size_t>(width);
    const auto wideHeight = static_cast<std::size_t>(height);
    if (wideWidth > std::numeric_limits<std::size_t>::max() / wideHeight) {
        throw Error("PC-98 indexed surface size overflows host size: " + id);
    }
    return wideWidth * wideHeight;
}

std::size_t checkedPartArea(const Pt1Part& part, const std::string& id) {
    return checkedArea(part.widthBytes, part.height, id + " PT1 part");
}

void validatePlaneSelection(std::uint8_t planeSelection) {
    if ((planeSelection & 0xf0U) != 0U) {
        throw Error("PC-98 plane selection contains bits outside planes 0..3");
    }
}

void validateImagePart(const Pt1Part& part, std::size_t area,
                       const std::string& id) {
    if (part.attribute != Pt1Attribute::Uncompressed &&
        part.attribute != Pt1Attribute::Compressed) {
        throw Error("PC-98 planar PUT requires a PT1 image part: " + id);
    }
    if (area > std::numeric_limits<std::size_t>::max() / 4U ||
        part.data.size() != area * 4U) {
        throw Error("PC-98 planar PUT requires exactly four complete source planes: " + id);
    }
}

std::uint32_t checkedDestinationX(Pc98ByteX destinationX,
                                 std::uint32_t sourceWidthBytes,
                                 std::uint32_t sourceHeight,
                                 std::uint32_t targetWidth,
                                 std::uint32_t targetHeight,
                                 const std::string& id) {
    const auto rect = toPixelRect(Pc98ByteRect{destinationX, 0,
                                               sourceWidthBytes, sourceHeight});
    if (rect.width > targetWidth || sourceHeight > targetHeight ||
        rect.x.value > targetWidth - rect.width) {
        throw Error("PC-98 planar operation exceeds surface " + id);
    }
    return rect.x.value;
}

std::size_t sourcePlaneOffset(const Pt1Part& part, std::size_t area,
                              std::uint32_t plane, std::uint32_t byteX,
                              std::uint32_t y) {
    return static_cast<std::size_t>(plane) * area +
           static_cast<std::size_t>(byteX) * part.height + y;
}

} // namespace

Pc98PixelRect toPixelRect(Pc98ByteRect rect) {
    if (rect.x.value > std::numeric_limits<std::uint32_t>::max() / 8U ||
        rect.widthBytes > std::numeric_limits<std::uint32_t>::max() / 8U) {
        throw Error("PC-98 byte-X rectangle overflows pixel coordinates");
    }
    return Pc98PixelRect{Pc98PixelX{rect.x.value * 8U}, rect.y,
                         rect.widthBytes * 8U, rect.height};
}

Pc98IndexedSurface::Pc98IndexedSurface(std::string id, std::uint32_t width,
                                       std::uint32_t height)
    : id_(std::move(id)), width_(width), height_(height),
      pixels_(checkedArea(width, height, id_), 0U) {
    if (id_.empty()) throw Error("PC-98 indexed surface id is empty");
}

Pc98IndexedSurface::Pc98IndexedSurface(
    std::string id, std::uint32_t width, std::uint32_t height,
    std::array<VideoRamView, 4> backingPlanes)
    : Pc98IndexedSurface(std::move(id), width, height) {
    if ((width_ & 7U) != 0U) {
        throw Error("PC-98 RAM-backed indexed surface width must be byte-aligned");
    }
    const auto widthBytes = width_ / 8U;
    for (const auto& plane : backingPlanes) {
        if (widthBytes > plane.strideBytes()) {
            throw Error("PC-98 RAM-backed surface exceeds source row pitch: " + id_);
        }
        (void)plane.byteOffset(widthBytes - 1U, height_ - 1U);
    }
    backingPlanes_ = std::move(backingPlanes);
}

const std::vector<std::uint8_t>& Pc98IndexedSurface::pixels() const {
    if (!backingPlanes_) return pixels_;
    // ARA is stored as four 1-bit planes. Decode one byte per plane rather
    // than calling pixelAt eight times (32 plane reads) for each source byte.
    const auto widthBytes = width_ / 8U;
    for (std::uint32_t y = 0; y < height_; ++y) {
        const auto row = static_cast<std::size_t>(y) * width_;
        for (std::uint32_t xByte = 0; xByte < widthBytes; ++xByte) {
            std::array<std::uint8_t, 4> bits{};
            for (std::size_t plane = 0; plane < 4U; ++plane)
                bits[plane] = (*backingPlanes_)[plane].read(xByte, y);
            for (std::uint32_t i = 0; i < 8U; ++i) {
                const auto bit = static_cast<std::uint8_t>(0x80U >> i);
                std::uint8_t color = 0;
                for (std::size_t plane = 0; plane < 4U; ++plane)
                    if ((bits[plane] & bit) != 0U)
                        color = static_cast<std::uint8_t>(color | (1U << plane));
                pixels_[row + static_cast<std::size_t>(xByte) * 8U + i] = color;
            }
        }
    }
    return pixels_;
}

void Pc98IndexedSurface::replaceFromRowMajor(
    std::span<const std::uint8_t> source, std::size_t sourceStride) {
    if (sourceStride < width_ || source.size() <
            (static_cast<std::size_t>(height_) - 1U) * sourceStride + width_) {
        throw Error("PC-98 indexed surface staging buffer is too small: " + id_);
    }
    // Reject invalid colors before changing VRAM, rather than leaving a
    // partially updated plane if the source buffer is malformed.
    for (std::uint32_t y = 0; y < height_; ++y)
        for (std::uint32_t x = 0; x < width_; ++x)
            validateColor(source[static_cast<std::size_t>(y) * sourceStride + x]);
    if (!backingPlanes_) {
        for (std::uint32_t y = 0; y < height_; ++y)
            std::copy_n(source.begin() + static_cast<std::ptrdiff_t>(
                            static_cast<std::size_t>(y) * sourceStride),
                        width_, pixels_.begin() + static_cast<std::ptrdiff_t>(
                            static_cast<std::size_t>(y) * width_));
        return;
    }
    const auto widthBytes = width_ / 8U;
    for (std::uint32_t y = 0; y < height_; ++y) {
        const auto row = static_cast<std::size_t>(y) * sourceStride;
        for (std::uint32_t xByte = 0; xByte < widthBytes; ++xByte) {
            std::array<std::uint8_t, 4> next{};
            const auto byteStart = row + static_cast<std::size_t>(xByte) * 8U;
            for (std::uint32_t i = 0; i < 8U; ++i) {
                const auto color = source[byteStart + i];
                const auto mask = static_cast<std::uint8_t>(0x80U >> i);
                for (std::size_t plane = 0; plane < 4U; ++plane)
                    if ((color & (1U << plane)) != 0U)
                        next[plane] = static_cast<std::uint8_t>(next[plane] | mask);
            }
            for (std::size_t plane = 0; plane < 4U; ++plane) {
                const auto& view = (*backingPlanes_)[plane];
                if (view.read(xByte, y) != next[plane])
                    view.write(xByte, y, next[plane]);
            }
        }
    }
}

void Pc98IndexedSurface::validateColor(std::uint8_t colorIndex) {
    if (colorIndex > 0x0fU) {
        throw Error("PC-98 indexed colour is outside the four-bit range");
    }
}

std::size_t Pc98IndexedSurface::offset(Pc98PixelX x, std::uint32_t y) const {
    if (x.value >= width_ || y >= height_) {
        throw Error("PC-98 indexed surface coordinate is outside " + id_);
    }
    return static_cast<std::size_t>(y) * width_ + x.value;
}

void Pc98IndexedSurface::clear(std::uint8_t colorIndex) {
    validateColor(colorIndex);
    if (backingPlanes_) {
        for (std::uint32_t plane = 0; plane < 4U; ++plane) {
            const auto value = (colorIndex & (1U << plane)) != 0U ? 0xffU : 0U;
            for (std::uint32_t y = 0; y < height_; ++y) {
                for (std::uint32_t xByte = 0; xByte < width_ / 8U; ++xByte) {
                    (*backingPlanes_)[plane].write(xByte, y,
                                                   static_cast<std::uint8_t>(value));
                }
            }
        }
        return;
    }
    std::fill(pixels_.begin(), pixels_.end(), colorIndex);
}

void Pc98IndexedSurface::setPixel(Pc98PixelX x, std::uint32_t y,
                                  std::uint8_t colorIndex) {
    validateColor(colorIndex);
    const auto pixelOffset = offset(x, y);
    if (backingPlanes_) {
        const auto byteX = x.value / 8U;
        const auto bit = static_cast<std::uint8_t>(0x80U >> (x.value & 7U));
        for (std::uint32_t plane = 0; plane < 4U; ++plane) {
            const auto current = (*backingPlanes_)[plane].read(byteX, y);
            const auto next = (colorIndex & (1U << plane)) != 0U
                ? static_cast<std::uint8_t>(current | bit)
                : static_cast<std::uint8_t>(current & ~bit);
            (*backingPlanes_)[plane].write(byteX, y, next);
        }
        return;
    }
    pixels_[pixelOffset] = colorIndex;
}

std::uint8_t Pc98IndexedSurface::pixelAt(Pc98PixelX x,
                                         std::uint32_t y) const {
    const auto pixelOffset = offset(x, y);
    if (backingPlanes_) {
        const auto byteX = x.value / 8U;
        const auto bit = static_cast<std::uint8_t>(0x80U >> (x.value & 7U));
        std::uint8_t color = 0U;
        for (std::uint32_t plane = 0; plane < 4U; ++plane) {
            if (((*backingPlanes_)[plane].read(byteX, y) & bit) != 0U) {
                color = static_cast<std::uint8_t>(color | (1U << plane));
            }
        }
        return color;
    }
    return pixels_[pixelOffset];
}

void Pc98IndexedSurface::putOpaque(
    std::span<const std::uint8_t> rowMajorPixels, std::uint32_t sourceWidth,
    std::uint32_t sourceHeight, Pc98ByteX destinationX,
    std::uint32_t destinationY) {
    const auto sourceSize = checkedArea(sourceWidth, sourceHeight, id_ + " PUT");
    if (rowMajorPixels.size() != sourceSize) {
        throw Error("PC-98 normal PUT source does not match its dimensions");
    }
    if ((sourceWidth & 7U) != 0U) {
        throw Error("PC-98 normal PUT source width is not byte-aligned");
    }
    const auto destination = toPixelRect(
        Pc98ByteRect{destinationX, destinationY, (sourceWidth + 7U) / 8U,
                     sourceHeight});
    if (sourceWidth > width_ || sourceHeight > height_ ||
        destination.x.value > width_ - sourceWidth ||
        destination.y > height_ - sourceHeight) {
        throw Error("PC-98 normal PUT rectangle exceeds surface " + id_);
    }
    if (std::any_of(rowMajorPixels.begin(), rowMajorPixels.end(),
                    [](std::uint8_t pixel) { return pixel > 0x0fU; })) {
        throw Error("PC-98 normal PUT contains a non-four-bit palette index");
    }

    // A PT1 source width is byte-aligned. Refuse partial final bytes rather
    // than silently inventing how the source clips sub-byte image widths.
    if (destination.width < sourceWidth) {
        throw Error("PC-98 normal PUT source width is not byte-aligned");
    }
    if (backingPlanes_) {
        for (std::uint32_t y = 0; y < sourceHeight; ++y) {
            const auto sourceOffset = static_cast<std::size_t>(y) * sourceWidth;
            for (std::uint32_t x = 0; x < sourceWidth; ++x) {
                setPixel(Pc98PixelX{destination.x.value + x}, destinationY + y,
                         rowMajorPixels[sourceOffset + x]);
            }
        }
        return;
    }
    for (std::uint32_t y = 0; y < sourceHeight; ++y) {
        const auto sourceOffset = static_cast<std::size_t>(y) * sourceWidth;
        const auto targetOffset =
            static_cast<std::size_t>(destinationY + y) * width_ + destination.x.value;
        std::copy_n(rowMajorPixels.begin() +
                        static_cast<std::ptrdiff_t>(sourceOffset),
                    sourceWidth,
                    pixels_.begin() + static_cast<std::ptrdiff_t>(targetOffset));
    }
}

void Pc98IndexedSurface::putPlanar(const Pt1Part& image,
                                   Pc98ByteX destinationX,
                                   std::uint32_t destinationY,
                                   std::uint8_t planeSelection) {
    validatePlaneSelection(planeSelection);
    const auto area = checkedPartArea(image, id_);
    validateImagePart(image, area, id_);
    const auto destinationPixelX = checkedDestinationX(
        destinationX, image.widthBytes, image.height, width_, height_, id_);
    if (destinationY > height_ - image.height) {
        throw Error("PC-98 planar PUT exceeds surface " + id_);
    }

    for (std::uint32_t byteX = 0; byteX < image.widthBytes; ++byteX) {
        for (std::uint32_t y = 0; y < image.height; ++y) {
            for (std::uint32_t dot = 0; dot < 8U; ++dot) {
                const auto targetX = destinationPixelX + byteX * 8U + dot;
                auto color = pixelAt(Pc98PixelX{targetX}, destinationY + y);
                const auto bit = static_cast<std::uint8_t>(0x80U >> dot);
                for (std::uint32_t plane = 0; plane < 4U; ++plane) {
                    const auto planeBit = static_cast<std::uint8_t>(1U << plane);
                    if ((planeSelection & planeBit) == 0U) continue;
                    const auto source = image.data[sourcePlaneOffset(
                        image, area, plane, byteX, y)];
                    color = static_cast<std::uint8_t>(color & ~planeBit);
                    if ((source & bit) != 0U) {
                        color = static_cast<std::uint8_t>(color | planeBit);
                    }
                }
                setPixel(Pc98PixelX{targetX}, destinationY + y, color);
            }
        }
    }
}

void Pc98IndexedSurface::putOrPlanar(const Pt1Part& image,
                                     Pc98ByteX destinationX,
                                     std::uint32_t destinationY,
                                     std::uint8_t planeSelection) {
    validatePlaneSelection(planeSelection);
    const auto area = checkedPartArea(image, id_);
    validateImagePart(image, area, id_);
    const auto destinationPixelX = checkedDestinationX(
        destinationX, image.widthBytes, image.height, width_, height_, id_);
    if (destinationY > height_ - image.height) {
        throw Error("PC-98 planar OR PUT exceeds surface " + id_);
    }

    for (std::uint32_t byteX = 0; byteX < image.widthBytes; ++byteX) {
        for (std::uint32_t y = 0; y < image.height; ++y) {
            for (std::uint32_t dot = 0; dot < 8U; ++dot) {
                const auto targetX = destinationPixelX + byteX * 8U + dot;
                auto color = pixelAt(Pc98PixelX{targetX}, destinationY + y);
                const auto bit = static_cast<std::uint8_t>(0x80U >> dot);
                for (std::uint32_t plane = 0; plane < 4U; ++plane) {
                    const auto planeBit = static_cast<std::uint8_t>(1U << plane);
                    if ((planeSelection & planeBit) == 0U) continue;
                    const auto source = image.data[sourcePlaneOffset(
                        image, area, plane, byteX, y)];
                    if ((source & bit) != 0U) {
                        color = static_cast<std::uint8_t>(color | planeBit);
                    }
                }
                setPixel(Pc98PixelX{targetX}, destinationY + y, color);
            }
        }
    }
}

void Pc98IndexedSurface::putOrSinglePlane(const Pt1Part& image,
                                          Pc98ByteX destinationX,
                                          std::uint32_t destinationY,
                                          std::uint8_t planeSelection) {
    validatePlaneSelection(planeSelection);
    const auto area = checkedPartArea(image, id_);
    validateImagePart(image, area, id_);
    const auto destinationPixelX = checkedDestinationX(
        destinationX, image.widthBytes, image.height, width_, height_, id_);
    if (destinationY > height_ - image.height) {
        throw Error("PC-98 single-plane OR PUT exceeds surface " + id_);
    }

    for (std::uint32_t byteX = 0; byteX < image.widthBytes; ++byteX) {
        for (std::uint32_t y = 0; y < image.height; ++y) {
            const auto source = image.data[sourcePlaneOffset(
                image, area, 0, byteX, y)];
            for (std::uint32_t dot = 0; dot < 8U; ++dot) {
                const auto targetX = destinationPixelX + byteX * 8U + dot;
                auto color = pixelAt(Pc98PixelX{targetX}, destinationY + y);
                if ((source & (0x80U >> dot)) != 0U) {
                    color = static_cast<std::uint8_t>(color | planeSelection);
                    setPixel(Pc98PixelX{targetX}, destinationY + y, color);
                }
            }
        }
    }
}

void Pc98IndexedSurface::applyPt1Mask(const Pt1Part& mask,
                                      Pc98ByteX destinationX,
                                      std::uint32_t destinationY,
                                      std::uint8_t planeSelection) {
    validatePlaneSelection(planeSelection);
    const auto area = checkedPartArea(mask, id_);
    if (mask.attribute != Pt1Attribute::Mask) {
        throw Error("PC-98 plane mask requires a PT1 attr3 record: " + id_);
    }
    const auto paddedArea = (area + 1U) & ~std::size_t(1U);
    if (area > std::numeric_limits<std::size_t>::max() / 4U ||
        (mask.data.size() != area && mask.data.size() != paddedArea &&
         mask.data.size() != area * 4U)) {
        throw Error("PC-98 attr3 mask has an unsupported decoded size: " + id_);
    }
    const auto destinationPixelX = checkedDestinationX(
        destinationX, mask.widthBytes, mask.height, width_, height_, id_);
    if (destinationY > height_ - mask.height) {
        throw Error("PC-98 plane mask exceeds surface " + id_);
    }

    for (std::uint32_t byteX = 0; byteX < mask.widthBytes; ++byteX) {
        for (std::uint32_t y = 0; y < mask.height; ++y) {
            // The RAM path in VCXRTW_MASK restores SI after each selected
            // plane call; all selected destination planes consume the same
            // first attr3 plane. A four-plane attr3 payload stays intact in
            // Pt1Part, while this particular consumer uses its first plane.
            const auto source = mask.data[
                static_cast<std::size_t>(byteX) * mask.height + y];
            for (std::uint32_t dot = 0; dot < 8U; ++dot) {
                const auto targetX = destinationPixelX + byteX * 8U + dot;
                auto color = pixelAt(Pc98PixelX{targetX}, destinationY + y);
                const auto sourceBit = static_cast<std::uint8_t>(0x80U >> dot);
                if ((source & sourceBit) == 0U) {
                    color = static_cast<std::uint8_t>(
                        color & static_cast<std::uint8_t>(~planeSelection));
                    setPixel(Pc98PixelX{targetX}, destinationY + y, color);
                }
            }
        }
    }
}

Pc98SurfaceSet::Pc98SurfaceSet()
    : hardwarePages_{Pc98IndexedSurface("hardware-page-0", kHardwareWidth,
                                        kHardwareHeight),
                     Pc98IndexedSurface("hardware-page-1", kHardwareWidth,
                                        kHardwareHeight)} {}

std::size_t Pc98SurfaceSet::hardwareIndex(std::uint8_t page) {
    if (page > 1U) throw Error("PC-98 hardware page index must be zero or one");
    return page;
}

void Pc98SurfaceSet::selectDisplayPage(std::uint8_t page) {
    (void)hardwareIndex(page);
    displayPage_ = page;
}

void Pc98SurfaceSet::selectWritePage(std::uint8_t page) {
    (void)hardwareIndex(page);
    writePage_ = page;
}

Pc98IndexedSurface& Pc98SurfaceSet::hardwarePage(std::uint8_t page) {
    return hardwarePages_[hardwareIndex(page)];
}

const Pc98IndexedSurface& Pc98SurfaceSet::hardwarePage(std::uint8_t page) const {
    return hardwarePages_[hardwareIndex(page)];
}

Pc98IndexedSurface& Pc98SurfaceSet::displaySurface() {
    return hardwarePage(displayPage_);
}

const Pc98IndexedSurface& Pc98SurfaceSet::displaySurface() const {
    return hardwarePage(displayPage_);
}

Pc98IndexedSurface& Pc98SurfaceSet::writeSurface() {
    return hardwarePage(writePage_);
}

const Pc98IndexedSurface& Pc98SurfaceSet::writeSurface() const {
    return hardwarePage(writePage_);
}

Pc98IndexedSurface& Pc98SurfaceSet::createVirtual(std::string id,
                                                   std::uint32_t width,
                                                   std::uint32_t height) {
    if (id.empty()) throw Error("PC-98 virtual surface id is empty");
    if (id == "hardware-page-0" || id == "hardware-page-1" ||
        virtualSurfaces_.contains(id)) {
        throw Error("PC-98 virtual surface id is already in use: " + id);
    }
    auto [it, inserted] = virtualSurfaces_.try_emplace(
        id, id, width, height);
    if (!inserted) throw Error("PC-98 virtual surface creation failed: " + id);
    return it->second;
}

Pc98IndexedSurface& Pc98SurfaceSet::createVirtualAra(
    Pc98VideoState& video, std::string id, std::uint32_t width,
    std::uint32_t height, Pc98Ara ara) {
    if (ara < Pc98Ara::Ara001 || ara > Pc98Ara::Ara004) {
        throw Error("PC-98 indexed surface adapter requires a four-plane ARA001..004 view");
    }
    if (id.empty() || id == "hardware-page-0" || id == "hardware-page-1" ||
        virtualSurfaces_.contains(id)) {
        throw Error("PC-98 virtual surface identity is empty, reserved, or duplicated");
    }
    auto [it, inserted] = virtualSurfaces_.try_emplace(
        id, id, width, height, video.araPlaneViews(ara));
    if (!inserted) throw Error("PC-98 virtual surface already exists: " + id);
    return it->second;
}

Pc98IndexedSurface& Pc98SurfaceSet::virtualSurface(const std::string& id) {
    const auto found = virtualSurfaces_.find(id);
    if (found == virtualSurfaces_.end()) {
        throw Error("PC-98 virtual surface was not created: " + id);
    }
    return found->second;
}

const Pc98IndexedSurface& Pc98SurfaceSet::virtualSurface(
    const std::string& id) const {
    const auto found = virtualSurfaces_.find(id);
    if (found == virtualSurfaces_.end()) {
        throw Error("PC-98 virtual surface was not created: " + id);
    }
    return found->second;
}

} // namespace pm2
