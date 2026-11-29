#include "pm2/pt1.hpp"

#include "pm2/error.hpp"

#include <algorithm>
#include <limits>
#include <string_view>

namespace pm2 {

std::optional<std::uint8_t> pt1ImagePixelAt(const Pt1Part& part,
                                            std::size_t xPixels,
                                            std::size_t yScanline) noexcept {
    if ((part.attribute != Pt1Attribute::Compressed &&
         part.attribute != Pt1Attribute::Uncompressed) ||
        part.widthBytes == 0U || part.height == 0U ||
        xPixels >= static_cast<std::size_t>(part.widthBytes) * 8U ||
        yScanline >= part.height) {
        return std::nullopt;
    }
    const auto planeSize = static_cast<std::size_t>(part.widthBytes) *
                           static_cast<std::size_t>(part.height);
    if (planeSize > std::numeric_limits<std::size_t>::max() / 4U ||
        part.data.size() != planeSize * 4U) return std::nullopt;
    const auto offset = (xPixels / 8U) * part.height + yScanline;
    const auto bit = static_cast<std::uint8_t>(0x80U >> (xPixels & 7U));
    std::uint8_t pixel = 0U;
    for (std::size_t plane = 0; plane < 4U; ++plane) {
        if ((part.data[plane * planeSize + offset] & bit) != 0U) {
            pixel = static_cast<std::uint8_t>(pixel | (1U << plane));
        }
    }
    return pixel;
}

std::optional<bool> pt1MaskKeepsDestinationAt(const Pt1Part& part,
                                              std::size_t xPixels,
                                              std::size_t yScanline) noexcept {
    if (part.attribute != Pt1Attribute::Mask || part.widthBytes == 0U ||
        part.height == 0U ||
        xPixels >= static_cast<std::size_t>(part.widthBytes) * 8U ||
        yScanline >= part.height) {
        return std::nullopt;
    }
    const auto planeSize = static_cast<std::size_t>(part.widthBytes) *
                           static_cast<std::size_t>(part.height);
    if (part.data.size() < planeSize) return std::nullopt;
    const auto offset = (xPixels / 8U) * part.height + yScanline;
    const auto bit = static_cast<std::uint8_t>(0x80U >> (xPixels & 7U));
    return (part.data[offset] & bit) != 0U;
}

namespace {

std::string where(const std::string& source) {
    return source.empty() ? std::string("PT1") : source;
}

std::uint16_t readLe16(std::span<const std::uint8_t> bytes,
                       std::size_t offset, const std::string& source) {
    if (offset > bytes.size() || bytes.size() - offset < 2) {
        throw Error("PT1 truncated 16-bit field in " + where(source));
    }
    return static_cast<std::uint16_t>(bytes[offset]) |
           static_cast<std::uint16_t>(bytes[offset + 1] << 8U);
}

std::size_t checkedProduct(std::size_t lhs, std::size_t rhs,
                           const std::string& source, std::string_view what) {
    if (rhs != 0 && lhs > std::numeric_limits<std::size_t>::max() / rhs) {
        throw Error("PT1 size overflow for " + std::string(what) + " in " +
                    where(source));
    }
    return lhs * rhs;
}

[[noreturn]] void invalid(const std::string& source, const std::string& detail) {
    throw Error("invalid PT1 " + detail + " in " + where(source));
}

void transposeImagePlanesToPartLayout(std::vector<std::uint8_t>& data,
                                      std::uint16_t widthBytes,
                                      std::uint16_t height) {
    const auto planeSize = static_cast<std::size_t>(widthBytes) * height;
    std::vector<std::uint8_t> columnMajor(data.size());
    for (std::size_t plane = 0; plane < 4U; ++plane) {
        const auto planeOffset = plane * planeSize;
        for (std::size_t row = 0; row < height; ++row) {
            for (std::size_t byteX = 0; byteX < widthBytes; ++byteX) {
                columnMajor[planeOffset + byteX * height + row] =
                    data[planeOffset + row * widthBytes + byteX];
            }
        }
    }
    data.swap(columnMajor);
}

} // namespace

std::vector<std::uint8_t> ClassicPt1Decoder::decodeCompressed(
    std::span<const std::uint8_t> bytes, const std::string& source) {
    if ((bytes.size() & 1U) != 0U) {
        invalid(source, "compressed stream has odd length");
    }

    std::vector<std::uint8_t> output;
    std::size_t cursor = 0;
    bool terminated = false;

    while (cursor < bytes.size()) {
        const auto token = readLe16(bytes, cursor, source);
        cursor += 2;
        if (token == 0) {
            terminated = true;
            break;
        }

        if ((token & 0x8000U) == 0U) {
            // IMAGE: token is a count of literal words.
            const auto wordCount = static_cast<std::size_t>(token);
            const auto literalBytes = checkedProduct(wordCount, 2, source,
                                                     "literal data");
            if (literalBytes > bytes.size() - cursor) {
                invalid(source, "literal token exceeds its stream");
            }
            output.insert(output.end(), bytes.begin() +
                                             static_cast<std::ptrdiff_t>(cursor),
                         bytes.begin() + static_cast<std::ptrdiff_t>(
                                             cursor + literalBytes));
            cursor += literalBytes;
            continue;
        }

        // COPY: the low 15 bits are a word count, followed by a backwards
        // distance in bytes.  The original REP MOVSW intentionally permits
        // overlap, so copying one byte at a time reproduces its LZ behaviour.
        const auto wordCount = static_cast<std::size_t>(token & 0x7FFFU);
        const auto copyBytes = checkedProduct(wordCount, 2, source, "copy");
        const auto distance = static_cast<std::size_t>(
            readLe16(bytes, cursor, source));
        cursor += 2;
        // The original instruction is forward REP MOVSW.  With a byte
        // distance of one, each source word includes the not-yet-written
        // destination byte; the retail corpus contains no such token, and a
        // byte-at-a-time LZ interpretation would invent a result for it.
        if (distance == 0) invalid(source, "copy distance is zero");
        if (distance == 1) {
            invalid(source,
                    "distance-one REP MOVSW depends on an unwritten destination byte");
        }
        if (distance > output.size()) {
            invalid(source, "copy distance is outside decoded output");
        }
        if (copyBytes > std::numeric_limits<std::size_t>::max() -
                            output.size()) {
            invalid(source, "decoded output is too large");
        }
        const auto sourceOffset = output.size() - distance;
        for (std::size_t i = 0; i < copyBytes; ++i) {
            const auto sourceIndex = sourceOffset + i;
            if (sourceIndex >= output.size()) {
                // A forward-overlapping copy reads bytes written by an
                // earlier iteration of this same token.  It must be
                // available at this point, otherwise the source distance is
                // malformed.
                invalid(source, "overlapping copy references future output");
            }
            output.push_back(output[sourceIndex]);
        }
    }

    if (!terminated) {
        invalid(source, "compressed stream has no END token");
    }
    if (cursor != bytes.size()) {
        invalid(source, "bytes follow compressed END token");
    }
    return output;
}

Pt1File ClassicPt1Decoder::decode(std::span<const std::uint8_t> bytes,
                                  const std::string& source) {
    Pt1File result;
    std::size_t cursor = 0;
    bool sawEnd = false;

    while (cursor < bytes.size()) {
        if (bytes.size() - cursor < 12) {
            invalid(source, "record header is truncated");
        }

        const auto recordOffset = cursor;
        const auto rawAttribute = readLe16(bytes, cursor, source);
        const auto x = readLe16(bytes, cursor + 2, source);
        const auto y = readLe16(bytes, cursor + 4, source);
        const auto widthBytes = readLe16(bytes, cursor + 6, source);
        const auto height = readLe16(bytes, cursor + 8, source);
        const auto dataLength = static_cast<std::size_t>(
            readLe16(bytes, cursor + 10, source));
        cursor += 12;

        if (rawAttribute == static_cast<std::uint16_t>(Pt1Attribute::End)) {
            // Files written by C1PATLDA normally end at EOF; an in-memory
            // parts buffer adds this 12-byte sentinel.  Accept either form,
            // but do not accept payload after the sentinel.
            sawEnd = true;
            if (dataLength != 0 || cursor != bytes.size()) {
                invalid(source, "END record is not the final empty record");
            }
            break;
        }

        if (dataLength > bytes.size() - cursor) {
            invalid(source, "record payload exceeds file bounds");
        }
        const auto attribute = static_cast<Pt1Attribute>(rawAttribute);
        if (attribute != Pt1Attribute::Binary &&
            (widthBytes == 0 || height == 0)) {
            invalid(source, "non-END record has zero dimensions");
        }

        const auto area = checkedProduct(static_cast<std::size_t>(widthBytes),
                                         static_cast<std::size_t>(height),
                                         source, "record area");
        std::vector<std::uint8_t> data;
        const auto payload = bytes.subspan(cursor, dataLength);
        switch (attribute) {
        case Pt1Attribute::Uncompressed: {
            const auto expected = checkedProduct(area, 4, source,
                                                  "uncompressed planes");
            if (payload.size() != expected) {
                invalid(source, "uncompressed record length does not match four planes");
            }
            data.assign(payload.begin(), payload.end());
            break;
        }
        case Pt1Attribute::Compressed: {
            data = decodeCompressed(payload, source);
            const auto expected = checkedProduct(area, 4, source,
                                                  "compressed planes");
            if (data.size() != expected) {
                invalid(source, "compressed record does not decode to four planes");
            }
            break;
        }
        case Pt1Attribute::Mask: {
            data = decodeCompressed(payload, source);
            const auto paddedArea = (area + 1U) & ~std::size_t(1U);
            const auto fourPlanes = checkedProduct(area, 4, source,
                                                   "mask planes");
            // Most mask records contain one column-major plane.  Historical
            // records produced by the mask GET path retain four planes (the
            // runtime consumes the first one); odd-sized one-plane buffers
            // carry one alignment byte because C1BUNPLE is word based.
            if (data.size() != area && data.size() != paddedArea &&
                data.size() != fourPlanes) {
                invalid(source, "mask record has an unsupported decoded size");
            }
            break;
        }
        case Pt1Attribute::Binary:
            // PATBPT/DATLOD routes binary records through the same
            // C1BUNPLE stream; palette and other non-image records therefore
            // have zero geometric dimensions but still carry word-LZ data.
            data = decodeCompressed(payload, source);
            break;
        case Pt1Attribute::End:
            invalid(source, "unexpected END record");
        default:
            // Preserve unknown attributes for diagnostics rather than
            // guessing a codec.  The classic renderer only consumes 1–3.
            data.assign(payload.begin(), payload.end());
            break;
        }

        // Raw captures are scanline streams (VRAMPUT_PLN). Compressed
        // PT1 images and masks are already column streams: MTXVRF and
        // MTXVRF_OR advance down VRAM before advancing to the next byte column.
        if (attribute == Pt1Attribute::Uncompressed) {
            transposeImagePlanesToPartLayout(data, widthBytes, height);
        }

        result.parts.push_back(Pt1Part{attribute, rawAttribute, x, y,
                                       widthBytes, height, std::move(data),
                                       recordOffset, static_cast<std::uint16_t>(dataLength)});
        cursor += dataLength;
    }

    if (result.parts.empty()) {
        invalid(source, "contains no parts");
    }
    if (sawEnd && cursor != bytes.size()) {
        invalid(source, "contains data after END record");
    }

    std::uint32_t maxXBytes = 0;
    std::uint32_t maxY = 0;
    for (const auto& part : result.parts) {
        if (part.attribute == Pt1Attribute::Binary) {
            continue;
        }
        const auto xEnd = static_cast<std::uint32_t>(part.x) +
                          static_cast<std::uint32_t>(part.widthBytes);
        const auto yEnd = static_cast<std::uint32_t>(part.y) +
                          static_cast<std::uint32_t>(part.height);
        maxXBytes = std::max(maxXBytes, xEnd);
        maxY = std::max(maxY, yEnd);
    }
    if (maxXBytes == 0 || maxY == 0) {
        // Palette/binary PT1 records are valid parts buffers but do not have
        // an image surface to expose.
        return result;
    }

    const auto pixelWidth = checkedProduct(static_cast<std::size_t>(maxXBytes),
                                           8, source, "pixel width");
    const auto pixelCount = checkedProduct(pixelWidth,
                                            static_cast<std::size_t>(maxY),
                                            source, "image pixels");
    if (pixelWidth > std::numeric_limits<std::uint32_t>::max() ||
        maxY > std::numeric_limits<std::uint32_t>::max()) {
        invalid(source, "image dimensions exceed 32-bit limits");
    }
    result.image.width = static_cast<std::uint32_t>(pixelWidth);
    result.image.height = maxY;
    result.image.pixels.assign(pixelCount, 0);
    // Pixels outside any part are transparent.  Direct image parts below are
    // made opaque; masked pairs overwrite their alpha from the AND mask.
    result.image.alpha.assign(pixelCount, 0U);

    // A mask part precedes its image part in all supplied classic visual
    // files.  The source's mask path reads one complete Y column at a time
    // (MTXVRF_AND), and the normal PSET path has the same column-major
    // parts-buffer layout.  Convert both forms to the row-major SDL surface
    // below.  In other words, a plane byte at (byteX, y) is stored at
    // byteX * height + y, not y * widthBytes + byteX.
    std::vector<bool> pairedImage(result.parts.size(), false);
    for (std::size_t i = 0; i + 1 < result.parts.size(); ++i) {
        const auto& mask = result.parts[i];
        const auto& image = result.parts[i + 1];
        if (mask.attribute != Pt1Attribute::Mask ||
            (image.attribute != Pt1Attribute::Compressed &&
             image.attribute != Pt1Attribute::Uncompressed) ||
            mask.x != image.x || mask.y != image.y ||
            mask.widthBytes != image.widthBytes ||
            mask.height != image.height) {
            continue;
        }
        pairedImage[i + 1] = true;

        const auto area = static_cast<std::size_t>(mask.widthBytes) *
                          static_cast<std::size_t>(mask.height);
        const auto planeSize = area;
        for (std::size_t row = 0; row < mask.height; ++row) {
            for (std::size_t byteX = 0; byteX < mask.widthBytes; ++byteX) {
                // The original mask stream is column-major.
                const auto maskByte = mask.data[byteX * mask.height + row];
                const auto planeOffset = byteX * mask.height + row;
                const auto baseX = (static_cast<std::size_t>(mask.x) + byteX) * 8U;
                const auto baseY = static_cast<std::size_t>(mask.y) + row;
                for (std::size_t bit = 0; bit < 8; ++bit) {
                    // PC-98's leftmost dot is the high bit of a VRAM byte.
                    const auto bitMask = static_cast<std::uint8_t>(0x80U >> bit);
                    const auto dst = baseY * pixelWidth + baseX + bit;
                    std::uint8_t colour = 0;
                    for (std::size_t plane = 0; plane < 4; ++plane) {
                        const auto planeByte = image.data[plane * planeSize + planeOffset];
                        if ((planeByte & bitMask) != 0U) {
                            colour = static_cast<std::uint8_t>(
                                colour | static_cast<std::uint8_t>(1U << plane));
                        }
                    }
                    result.image.pixels[dst] = colour;
                    // Mask bytes are ANDed before PSET: one means preserve
                    // the old VRAM dot, zero means the image owns the dot.
                    result.image.alpha[dst] =
                        (maskByte & bitMask) == 0U ? 255U : 0U;
                }
            }
        }
        ++i;
    }

    // If a file contains only unmasked image parts, expose them as opaque.
    // This is useful for background resources and mirrors direct C1PATPUT.
    for (std::size_t partIndex = 0; partIndex < result.parts.size(); ++partIndex) {
        const auto& part = result.parts[partIndex];
        if ((part.attribute != Pt1Attribute::Compressed &&
             part.attribute != Pt1Attribute::Uncompressed) ||
            pairedImage[partIndex]) {
            continue;
        }
        const auto area = static_cast<std::size_t>(part.widthBytes) *
                          static_cast<std::size_t>(part.height);
        const auto planeSize = area;
        for (std::size_t row = 0; row < part.height; ++row) {
            for (std::size_t byteX = 0; byteX < part.widthBytes; ++byteX) {
                const auto planeOffset = byteX * part.height + row;
                const auto baseX = (static_cast<std::size_t>(part.x) + byteX) * 8U;
                const auto baseY = static_cast<std::size_t>(part.y) + row;
                for (std::size_t bit = 0; bit < 8; ++bit) {
                    const auto bitMask = static_cast<std::uint8_t>(0x80U >> bit);
                    const auto dst = baseY * pixelWidth + baseX + bit;
                    std::uint8_t colour = 0;
                    for (std::size_t plane = 0; plane < 4; ++plane) {
                        const auto planeByte = part.data[plane * planeSize + planeOffset];
                        if ((planeByte & bitMask) != 0U) {
                            colour = static_cast<std::uint8_t>(
                                colour | static_cast<std::uint8_t>(1U << plane));
                        }
                    }
                    result.image.pixels[dst] = colour;
                    result.image.alpha[dst] = 255U;
                }
            }
        }
    }

    return result;
}

} // namespace pm2
