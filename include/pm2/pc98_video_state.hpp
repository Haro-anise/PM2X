#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace pm2 {

struct RetailBackgroundState {
    bool active{};
    int selectedBank{};
    // Pixel combine mode of the most recent pattern transfer. PTMD's overlap
    // request is tracked separately and is not a bitwise pixel operation.
    int mode{};
    int record{-1};
    int destinationXBytes{};
    int destinationY{};
    int width{640};
    int height{400};
    bool fullScreen{};
    std::string resource;
    std::string sourceScript;
    std::size_t sourceLine{};
    std::vector<std::uint8_t> indexedPixels;
    // Compatibility coverage for the existing compositor. It is not a
    // hardware plane, and indexed color zero is still a real page value.
    std::vector<std::uint8_t> alpha;
};

enum class HardwarePage : std::uint8_t { Page0 = 0, Page1 = 1 };

enum class Pc98Ara : std::uint8_t {
    Ara001 = 1, Ara002, Ara003, Ara004, Ara005,
    Ara006, Ara007, Ara008, Ara009,
};

// A byte allocation retains its original base and exact source allocation
// size. ARA alignment shifts the usable view into this allocation; it does
// not allocate an additional alignment-sized tail.
class VideoRamBacking {
public:
    static constexpr std::uint8_t kMaximumAlignmentDisplacement = 240;

    VideoRamBacking(std::string id, std::size_t allocationBytes,
                    std::uint8_t alignmentDisplacement = 0);

    const std::string& id() const noexcept { return id_; }
    std::size_t allocationBytes() const noexcept { return bytes_.size(); }
    std::uint8_t alignmentDisplacement() const noexcept {
        return alignmentDisplacement_;
    }
    const std::vector<std::uint8_t>& bytes() const noexcept { return bytes_; }
    std::uint8_t readAlignedOffset(std::size_t offset) const;
    void writeAlignedOffset(std::size_t offset, std::uint8_t value);
    void clear() noexcept;

private:
    std::string id_;
    std::uint8_t alignmentDisplacement_{};
    std::vector<std::uint8_t> bytes_;
};

// Byte address view into shared original RAM. X advances one byte; Y advances
// by the source pitch. X may exceed the nominal pitch when the original
// routine copies a rectangle across row/plane boundaries; allocation bounds
// remain authoritative.
class VideoRamView {
public:
    VideoRamView(std::shared_ptr<VideoRamBacking> backing, std::string id,
                 std::uint32_t baseOffset, std::uint32_t strideBytes);

    const std::string& id() const noexcept { return id_; }
    const std::string& backingId() const noexcept { return backing_->id(); }
    std::uint32_t strideBytes() const noexcept { return strideBytes_; }
    std::uint32_t baseOffset() const noexcept { return baseOffset_; }
    std::size_t byteOffset(std::uint32_t xBytes, std::uint32_t y) const;
    std::uint8_t read(std::uint32_t xBytes, std::uint32_t y) const;
    void write(std::uint32_t xBytes, std::uint32_t y, std::uint8_t value) const;

private:
    std::size_t alignedOffset(std::uint32_t xBytes, std::uint32_t y) const;

    std::shared_ptr<VideoRamBacking> backing_;
    std::string id_;
    std::uint32_t baseOffset_{};
    std::uint32_t strideBytes_{};
};

void copyForwardPlanar(const std::array<VideoRamView, 4>& source,
                       const std::array<VideoRamView, 4>& destination,
                       std::uint32_t sourceXBytes, std::uint32_t sourceY,
                       std::uint32_t destinationXBytes,
                       std::uint32_t destinationY,
                       std::uint32_t widthBytes, std::uint32_t height);

struct GraphBytePoint {
    std::int32_t xBytes{};
    std::int32_t yScanline{};
};

struct GraphPixelPoint {
    std::int32_t xPixels{};
    std::int32_t yScanline{};
};

struct GraphByteRect {
    GraphBytePoint origin;
    std::int32_t widthBytes{};
    std::int32_t heightScanlines{};
};

enum class DestinationMode : std::uint8_t {
    CallerAbsolute,
    CallerPlusPartHeader,
};

struct GraphByteCropPlacement {
    GraphByteRect source;
    GraphBytePoint destination;
};

std::optional<GraphPixelPoint> toGraphPixelPoint(GraphBytePoint point) noexcept;
std::optional<GraphBytePoint> resolveGraphDestination(
    DestinationMode mode, GraphBytePoint caller,
    GraphBytePoint partHeader) noexcept;
std::optional<GraphByteRect> cropGraphSource(
    GraphByteRect bounds, GraphByteRect localCrop) noexcept;
std::optional<GraphByteCropPlacement> placeGraphCrop(
    GraphByteRect bounds, GraphByteRect localCrop,
    GraphBytePoint destination) noexcept;
std::optional<std::int32_t> inclusiveGraphExtent(
    std::int32_t start, std::int32_t end) noexcept;

struct Pc98VideoSnapshot {
    HardwarePage displayPage{HardwarePage::Page0};
    HardwarePage writePage{HardwarePage::Page0};
    std::uint64_t revision{};
};

class Pc98VideoState {
public:
    Pc98VideoState(std::uint8_t vvramAlignmentDisplacement = 0,
                   std::uint8_t procwrkAlignmentDisplacement = 0,
                   std::uint8_t partbufAlignmentDisplacement = 0);

    void reset();
    void selectPages(HardwarePage displayPage, HardwarePage writePage);
    HardwarePage displayPage() const noexcept { return displayPage_; }
    HardwarePage writePage() const noexcept { return writePage_; }
    // Bridge for existing commands. The returned vectors are the owner's
    // actual selected page storage; a mutable borrow advances the revision.
    RetailBackgroundState& legacyWritePage() noexcept;
    const RetailBackgroundState& legacyWritePage() const noexcept;
    const RetailBackgroundState& page(HardwarePage page) const;
    // Return an immutable-by-copy display value for the renderer/DTO layer.
    RetailBackgroundState displaySurfaceSnapshot() const;
    void copyPage(HardwarePage source, HardwarePage destination);
    Pc98VideoSnapshot snapshot() const;
    VideoRamView araPlaneView(Pc98Ara ara, std::uint8_t plane) const;
    std::array<VideoRamView, 4> araPlaneViews(Pc98Ara ara) const;
    std::shared_ptr<VideoRamBacking> videoRamBacking(std::string_view id);
    std::shared_ptr<const VideoRamBacking> videoRamBacking(
        std::string_view id) const;

private:
    static std::size_t pageIndex(HardwarePage page) noexcept;
    std::array<RetailBackgroundState, 2> pages_;
    HardwarePage displayPage_{HardwarePage::Page0};
    HardwarePage writePage_{HardwarePage::Page0};
    std::uint64_t revision_{};
    std::array<std::shared_ptr<VideoRamBacking>, 3> ramBackings_;
};

} // namespace pm2
