#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace pm2 {

// The PC-98/DOS classic visual files are "parts buffers".  Coordinates and
// widths are VRAM byte coordinates (one byte represents eight horizontal
// pixels), not SDL pixel coordinates.
enum class Pt1Attribute : std::uint16_t {
    End = 0,
    Uncompressed = 1,
    Compressed = 2,
    Mask = 3,
    Binary = 4,
};

struct Pt1Part {
    Pt1Attribute attribute{Pt1Attribute::End};
    std::uint16_t rawAttribute{};
    std::uint16_t x{};
    std::uint16_t y{};
    std::uint16_t widthBytes{};
    std::uint16_t height{};
    std::vector<std::uint8_t> data;
    std::size_t fileOffset{};
    // Length of the payload in the record header, before decoding.
    std::optional<std::uint16_t> encodedPayloadSize;

    std::optional<std::size_t> recordSizeInBank() const noexcept {
        constexpr std::size_t headerSize = 12;
        if (encodedPayloadSize) return headerSize + *encodedPayloadSize;
        if (attribute == Pt1Attribute::Uncompressed) return headerSize + data.size();
        return std::nullopt;
    }
};

struct Pt1IndexedImage {
    // Pixel dimensions after expanding each VRAM byte to eight pixels.
    std::uint32_t width{};
    std::uint32_t height{};
    // Four-bit PC-98 colour indices, row-major.  The alpha channel is kept
    // separately because the original renderer uses a mask-and-PSET pair.
    std::vector<std::uint8_t> pixels;
    std::vector<std::uint8_t> alpha;
};

struct Pt1File {
    std::vector<Pt1Part> parts;
    Pt1IndexedImage image;
    // Partial reads and record deletion can make the bank's records differ
    // from a fresh decode of the resource used to create them.
    bool resourceSubset{};
};

// Read one decoded, four-plane image part in its source record coordinates.
// Internal image data is plane-major, then byte-column-major within each
// plane. Classic image payloads arrive row-major and the decoder transposes
// them; attr3 mask data already uses the column-major MTXVRF_AND layout.
// `xPixels` is local to the part, not to Pt1File::image's flattened preview.
std::optional<std::uint8_t> pt1ImagePixelAt(const Pt1Part& part,
                                           std::size_t xPixels,
                                           std::size_t yScanline) noexcept;

// True means the original AND mask preserves the destination pixel. This is
// deliberately separate from preview alpha, whose convention is inverted.
std::optional<bool> pt1MaskKeepsDestinationAt(const Pt1Part& part,
                                              std::size_t xPixels,
                                              std::size_t yScanline) noexcept;

class ClassicPt1Decoder {
public:
    // Decode a classic PC-98/DOS PT1 parts buffer.  The input is the logical
    // file bytes obtained through ResourceProvider; no physical archive name
    // is required.  The optional source string is included in diagnostics.
    static Pt1File decode(std::span<const std::uint8_t> bytes,
                          const std::string& source = {});

    // Decode the word-LZ stream used by C1BUNPLE/DATPL3A.  The returned bytes
    // are exactly the destination stream written by the original routine.
    static std::vector<std::uint8_t> decodeCompressed(
        std::span<const std::uint8_t> bytes, const std::string& source = {});
};

} // namespace pm2
