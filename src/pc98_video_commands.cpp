#include "pm2/pc98_video_commands.hpp"

#include "pm2/error.hpp"

#include <algorithm>
#include <array>
#include <limits>
#include <string>
#include <vector>

namespace pm2 {
namespace {

constexpr std::uint32_t kPartstHeaderBytes = 12U;
constexpr std::uint32_t kPartbufBytes = 65536U;

std::size_t checkedSurfaceSize(const RetailBackgroundState& surface,
                               std::string_view label) {
    if (surface.width <= 0 || surface.height <= 0 ||
        static_cast<std::size_t>(surface.width) >
            std::numeric_limits<std::size_t>::max() /
                static_cast<std::size_t>(surface.height)) {
        throw Error("PC-98 " + std::string(label) + " surface geometry is invalid");
    }
    const auto size = static_cast<std::size_t>(surface.width) *
                      static_cast<std::size_t>(surface.height);
    if (surface.indexedPixels.size() != size || surface.alpha.size() != size) {
        throw Error("PC-98 " + std::string(label) + " surface storage is invalid");
    }
    return size;
}

void validatePart(const Pt1Part& part, bool mask) {
    if (part.widthBytes == 0U || part.height == 0U) {
        throw Error("PC-98 PUT source part has zero dimensions");
    }
    const auto planeSize = static_cast<std::size_t>(part.widthBytes) *
                           static_cast<std::size_t>(part.height);
    if (mask) {
        const auto paddedPlaneSize = (planeSize + 1U) & ~std::size_t(1U);
        if (part.attribute != Pt1Attribute::Mask ||
            (part.data.size() != planeSize &&
             part.data.size() != paddedPlaneSize &&
             part.data.size() != planeSize * 4U)) {
            throw Error("PC-98 masked PUT requires one complete mask plane");
        }
    } else if ((part.attribute != Pt1Attribute::Uncompressed &&
                part.attribute != Pt1Attribute::Compressed) ||
               planeSize > std::numeric_limits<std::size_t>::max() / 4U ||
               part.data.size() != planeSize * 4U) {
        throw Error("PC-98 PUT requires four complete image planes");
    }
}

std::uint8_t partPixel(const Pt1Part& part, std::uint32_t xPixels,
                       std::uint32_t y) {
    std::uint8_t result = 0U;
    const auto byteX = xPixels / 8U;
    const auto bit = static_cast<std::uint8_t>(0x80U >> (xPixels & 7U));
    const auto area = static_cast<std::size_t>(part.widthBytes) * part.height;
    for (std::uint32_t plane = 0; plane < 4U; ++plane) {
        const auto offset = static_cast<std::size_t>(plane) * area +
                            static_cast<std::size_t>(byteX) * part.height + y;
        if ((part.data[offset] & bit) != 0U) {
            result = static_cast<std::uint8_t>(result | (1U << plane));
        }
    }
    return result;
}

std::uint16_t readWord(const VideoRamView& bytes, std::uint32_t offset) {
    const auto low = bytes.read(offset, 0U);
    const auto high = bytes.read(offset + 1U, 0U);
    return static_cast<std::uint16_t>(low |
        (static_cast<std::uint16_t>(high) << 8U));
}

void writeWord(const VideoRamView& bytes, std::uint32_t offset,
               std::uint16_t value) {
    bytes.write(offset, 0U, static_cast<std::uint8_t>(value & 0xffU));
    bytes.write(offset + 1U, 0U,
                static_cast<std::uint8_t>((value >> 8U) & 0xffU));
}

VideoRamView partbufBytes(Pc98VideoState& video) {
    return VideoRamView(video.videoRamBacking("PARTBUF"), "PARTBUF-PT1-RECORD",
                        0U, 1U);
}

} // namespace

Pt1Part CapturedVram::readCurrent() const {
    if (allocationBytes_ < kPartstHeaderBytes) {
        throw Error("captured VRAM allocation is shorter than a PARTST header");
    }
    const auto attr = readWord(bytes_, offset_);
    const auto x = readWord(bytes_, offset_ + 2U);
    const auto y = readWord(bytes_, offset_ + 4U);
    const auto widthBytes = readWord(bytes_, offset_ + 6U);
    const auto height = readWord(bytes_, offset_ + 8U);
    const auto dataBytes = readWord(bytes_, offset_ + 10U);
    const auto area = static_cast<std::uint64_t>(widthBytes) * height;
    const auto expectedDataBytes = area * 4U;
    const auto recordBytes = static_cast<std::uint64_t>(kPartstHeaderBytes) +
                             dataBytes;
    if (attr != static_cast<std::uint16_t>(Pt1Attribute::Uncompressed) ||
        widthBytes == 0U || height == 0U || expectedDataBytes != dataBytes ||
        recordBytes > allocationBytes_ || recordBytes > kPartbufBytes - offset_) {
        throw Error("captured VRAM PARTST header is invalid or overwritten");
    }

    Pt1Part result;
    result.attribute = Pt1Attribute::Uncompressed;
    result.rawAttribute = attr;
    result.x = x;
    result.y = y;
    result.widthBytes = widthBytes;
    result.height = height;
    result.fileOffset = offset_;
    result.data.resize(dataBytes);
    for (std::uint32_t index = 0; index < dataBytes; ++index) {
        const auto plane = index / static_cast<std::uint32_t>(area);
        const auto withinPlane = index % static_cast<std::uint32_t>(area);
        const auto column = withinPlane / height;
        const auto row = withinPlane % height;
        const auto rawIndex = plane * static_cast<std::uint32_t>(area) +
                              row * widthBytes + column;
        result.data[index] = bytes_.read(offset_ + kPartstHeaderBytes + rawIndex, 0U);
    }
    return result;
}

std::size_t Pc98VideoCommands::put(RetailBackgroundState& target,
                                   const Pt1Part& image, const Pt1Part* mask,
                                   const Pc98PutRequest& request,
                                   std::span<const std::uint8_t> sourceAlpha) {
    const bool maskOnly = request.operation == Pc98PutOperation::MaskAnd;
    validatePart(image, maskOnly);
    if ((request.planeSelection & 0xf0U) != 0U) {
        throw Error("PC-98 PUT plane selection contains bits outside 0..3");
    }
    if (request.operation == Pc98PutOperation::MaskAndOr) {
        if (mask == nullptr) {
            throw Error("PC-98 mask-and-OR PUT requires a mask part");
        }
        validatePart(*mask, true);
        if (mask->widthBytes != image.widthBytes || mask->height != image.height) {
            throw Error("PC-98 PUT mask and image geometry differ");
        }
    } else if (mask != nullptr) {
        throw Error("PC-98 unmasked PUT was given a mask part");
    }
    if (maskOnly) mask = &image;
    const auto targetSize = checkedSurfaceSize(target, "PUT target");
    const auto imageWidth = static_cast<std::uint32_t>(image.widthBytes) * 8U;
    if (request.source.x.value > imageWidth ||
        request.source.width > imageWidth - request.source.x.value ||
        request.source.y > image.height ||
        request.source.height > image.height - request.source.y) {
        throw Error("PC-98 PUT source rectangle exceeds its PT1 part");
    }
    const auto sourceArea = static_cast<std::size_t>(request.source.width) *
                            request.source.height;
    if (!sourceAlpha.empty() && sourceAlpha.size() != sourceArea) {
        throw Error("PC-98 PUT alpha plane does not match its source rectangle");
    }

    const auto selectedPlanes = request.planeSelection;
    if (selectedPlanes == 0U) return 0U;
    const auto unselectedPlanes = static_cast<std::uint8_t>(~selectedPlanes);
    std::size_t changed = 0U;
    for (std::uint32_t localY = 0; localY < request.source.height; ++localY) {
        const auto destinationY = static_cast<std::int64_t>(request.destination.yScanline) +
                                  localY;
        if (!request.planarLinearAddressing &&
            (destinationY < 0 || destinationY >= target.height)) {
            continue;
        }
        for (std::uint32_t localX = 0; localX < request.source.width; ++localX) {
            const auto destinationX = static_cast<std::int64_t>(request.destination.xPixels) +
                                     localX;
            std::int64_t targetOffsetSigned = 0;
            if (request.planarLinearAddressing) {
                targetOffsetSigned = destinationY * target.width + destinationX;
                if (targetOffsetSigned < 0 ||
                    static_cast<std::uint64_t>(targetOffsetSigned) >= targetSize) {
                    continue;
                }
            } else {
                if (destinationX < 0 || destinationX >= target.width) continue;
                targetOffsetSigned = destinationY * target.width + destinationX;
            }
            const auto sourceX = request.source.x.value + localX;
            const auto sourceY = request.source.y + localY;
            const auto sourceColor = maskOnly ? std::uint8_t{0}
                : static_cast<std::uint8_t>(partPixel(image, sourceX, sourceY) & selectedPlanes);
            bool keepDestination = true;
            if (mask != nullptr) {
                const auto maskByteX = sourceX / 8U;
                const auto maskBit = static_cast<std::uint8_t>(0x80U >> (sourceX & 7U));
                const auto maskOffset = static_cast<std::size_t>(maskByteX) * mask->height +
                                        sourceY;
                keepDestination = (mask->data[maskOffset] & maskBit) != 0U;
            }
            const auto targetOffset = static_cast<std::size_t>(targetOffsetSigned);
            auto destinationColor = target.indexedPixels[targetOffset];
            if (request.operation == Pc98PutOperation::Replace) {
                destinationColor = static_cast<std::uint8_t>(
                    (destinationColor & unselectedPlanes) | sourceColor);
            } else if (request.operation == Pc98PutOperation::Or) {
                destinationColor = static_cast<std::uint8_t>(
                    destinationColor | sourceColor);
            } else {
                const auto kept = keepDestination ?
                    static_cast<std::uint8_t>(destinationColor & selectedPlanes) : 0U;
                destinationColor = static_cast<std::uint8_t>(
                    (destinationColor & unselectedPlanes) | kept | sourceColor);
            }
            target.indexedPixels[targetOffset] = destinationColor;

            if (mask != nullptr) {
                if (!keepDestination || sourceColor != 0U) {
                    target.alpha[targetOffset] = 255U;
                }
            } else if (request.operation == Pc98PutOperation::Or) {
                if (sourceColor != 0U) target.alpha[targetOffset] = 255U;
            } else {
                target.alpha[targetOffset] = sourceAlpha.empty()
                    ? 255U
                    : sourceAlpha[static_cast<std::size_t>(localY) *
                                      request.source.width + localX];
            }
            ++changed;
        }
    }
    (void)targetSize;
    return changed;
}

CapturedVram Pc98VideoCommands::capture(Pc98VideoState& video,
                                       HardwarePage sourcePage,
                                       std::uint32_t destinationOffset,
                                       Pc98ByteRect source) {
    return capture(video, video.page(sourcePage), destinationOffset, source);
}

CapturedVram Pc98VideoCommands::capture(
    Pc98VideoState& video, const RetailBackgroundState& sourceSurface,
    std::uint32_t destinationOffset, Pc98ByteRect source) {
    const auto sourceSize = checkedSurfaceSize(sourceSurface, "capture source");
    if (source.x.value > static_cast<std::uint32_t>(sourceSurface.width / 8) ||
        source.widthBytes == 0U ||
        source.widthBytes > static_cast<std::uint32_t>(sourceSurface.width / 8) -
                                source.x.value ||
        source.y > static_cast<std::uint32_t>(sourceSurface.height) ||
        source.height == 0U || source.height >
            static_cast<std::uint32_t>(sourceSurface.height) - source.y) {
        throw Error("PC-98 capture rectangle is outside its source page");
    }
    const auto planeSize = static_cast<std::uint64_t>(source.widthBytes) *
                           source.height;
    const auto dataBytes = planeSize * 4U;
    const auto allocationBytes = static_cast<std::uint64_t>(kPartstHeaderBytes) +
                                 dataBytes;
    if (dataBytes > std::numeric_limits<std::uint16_t>::max() ||
        allocationBytes > std::numeric_limits<std::uint32_t>::max() ||
        destinationOffset > kPartbufBytes ||
        allocationBytes > kPartbufBytes - destinationOffset) {
        throw Error("PC-98 capture record exceeds PARTBUF bounds");
    }
    const auto backing = video.videoRamBacking("PARTBUF");
    if (destinationOffset + allocationBytes + backing->alignmentDisplacement() >
        backing->allocationBytes()) {
        throw Error("PC-98 capture record exceeds aligned PARTBUF bounds");
    }
    const auto pixelsWide = source.widthBytes * 8U;
    const auto planeBytes = static_cast<std::size_t>(planeSize);
    std::vector<std::uint8_t> payload(static_cast<std::size_t>(dataBytes), 0U);
    for (std::uint32_t plane = 0; plane < 4U; ++plane) {
        for (std::uint32_t byteX = 0; byteX < source.widthBytes; ++byteX) {
            for (std::uint32_t row = 0; row < source.height; ++row) {
                std::uint8_t packed = 0U;
                for (std::uint32_t dot = 0; dot < 8U; ++dot) {
                    const auto x = (source.x.value + byteX) * 8U + dot;
                    const auto y = source.y + row;
                    const auto index = static_cast<std::size_t>(y) *
                                           static_cast<std::size_t>(sourceSurface.width) + x;
                    const auto color = sourceSurface.indexedPixels[index];
                    if (color > 0x0fU) {
                        throw Error("PC-98 capture source contains a non-four-bit pixel");
                    }
                    if ((color & (1U << plane)) != 0U) {
                        packed = static_cast<std::uint8_t>(packed | (0x80U >> dot));
                    }
                }
                payload[static_cast<std::size_t>(plane) * planeBytes +
                        static_cast<std::size_t>(row) * source.widthBytes + byteX] = packed;
            }
        }
    }
    (void)sourceSize;
    (void)pixelsWide;

    auto bytes = partbufBytes(video);
    writeWord(bytes, destinationOffset,
              static_cast<std::uint16_t>(Pt1Attribute::Uncompressed));
    writeWord(bytes, destinationOffset + 2U,
              static_cast<std::uint16_t>(source.x.value));
    writeWord(bytes, destinationOffset + 4U,
              static_cast<std::uint16_t>(source.y));
    writeWord(bytes, destinationOffset + 6U,
              static_cast<std::uint16_t>(source.widthBytes));
    writeWord(bytes, destinationOffset + 8U,
              static_cast<std::uint16_t>(source.height));
    writeWord(bytes, destinationOffset + 10U,
              static_cast<std::uint16_t>(dataBytes));
    for (std::uint32_t index = 0; index < dataBytes; ++index) {
        bytes.write(destinationOffset + kPartstHeaderBytes + index, 0U,
                    payload[index]);
    }
    return CapturedVram(std::move(bytes), destinationOffset,
                        static_cast<std::uint32_t>(allocationBytes));
}

CapturedVram Pc98VideoCommands::locate(Pc98VideoState& video,
                                       std::uint32_t offset,
                                       std::uint32_t allocationBytes) {
    if (allocationBytes < kPartstHeaderBytes || offset > kPartbufBytes ||
        allocationBytes > kPartbufBytes - offset) {
        throw Error("captured VRAM locator is outside PARTBUF");
    }
    auto bytes = partbufBytes(video);
    const auto displacement = video.videoRamBacking("PARTBUF")
                                  ->alignmentDisplacement();
    if (offset + allocationBytes + displacement > kPartbufBytes) {
        throw Error("captured VRAM locator exceeds aligned PARTBUF bounds");
    }
    return CapturedVram(std::move(bytes), offset, allocationBytes);
}

void Pc98VideoCommands::copyRect(const RetailBackgroundState& source,
                                 RetailBackgroundState& destination,
                                 Pc98ByteRect sourceRect,
                                 Pc98ByteX destinationX,
                                 std::uint32_t destinationY) {
    (void)checkedSurfaceSize(source, "copy source");
    (void)checkedSurfaceSize(destination, "copy destination");
    if (sourceRect.widthBytes == 0U || sourceRect.height == 0U ||
        sourceRect.x.value > static_cast<std::uint32_t>(source.width / 8) ||
        sourceRect.widthBytes > static_cast<std::uint32_t>(source.width / 8) -
                                    sourceRect.x.value ||
        sourceRect.y > static_cast<std::uint32_t>(source.height) ||
        sourceRect.height > static_cast<std::uint32_t>(source.height) - sourceRect.y ||
        destinationX.value > static_cast<std::uint32_t>(destination.width / 8) ||
        sourceRect.widthBytes > static_cast<std::uint32_t>(destination.width / 8) -
                                    destinationX.value ||
        destinationY > static_cast<std::uint32_t>(destination.height) ||
        sourceRect.height > static_cast<std::uint32_t>(destination.height) -
                                destinationY) {
        throw Error("PC-98 copy rectangle is outside its owner page");
    }

    const auto sourceX = sourceRect.x.value * 8U;
    const auto targetX = destinationX.value * 8U;
    for (std::uint32_t row = 0; row < sourceRect.height; ++row) {
        const auto sourceRow = static_cast<std::size_t>(sourceRect.y + row) *
                                   static_cast<std::size_t>(source.width) + sourceX;
        const auto targetRow = static_cast<std::size_t>(destinationY + row) *
                                   static_cast<std::size_t>(destination.width) + targetX;
        for (std::uint32_t byteX = 0; byteX < sourceRect.widthBytes; ++byteX) {
            for (std::uint32_t dot = 0; dot < 8U; ++dot) {
                const auto offset = static_cast<std::size_t>(byteX * 8U + dot);
                destination.indexedPixels[targetRow + offset] =
                    static_cast<std::uint8_t>(source.indexedPixels[sourceRow + offset] & 0x0fU);
                destination.alpha[targetRow + offset] = source.alpha[sourceRow + offset];
            }
        }
    }
    destination.active = std::any_of(destination.alpha.begin(), destination.alpha.end(),
                                     [](std::uint8_t value) { return value != 0U; });
}

void Pc98VideoCommands::copyPage(Pc98VideoState& video, HardwarePage source,
                                 HardwarePage destination) {
    video.copyPage(source, destination);
}

void Pc98VideoCommands::selectPages(Pc98VideoState& video,
                                    HardwarePage display,
                                    HardwarePage write) {
    video.selectPages(display, write);
}

} // namespace pm2
