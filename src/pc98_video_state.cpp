#include "pm2/pc98_video_state.hpp"

#include "pm2/error.hpp"

#include <algorithm>
#include <limits>

namespace pm2 {
namespace {

constexpr int kPageWidth = 640;
constexpr int kPageHeight = 400;
constexpr std::size_t kPagePixels =
    static_cast<std::size_t>(kPageWidth) * kPageHeight;
constexpr std::size_t kVvVramBytes = 65536U;
constexpr std::size_t kProcwrkBytes = 52200U;
constexpr std::size_t kPartbufBytes = 65536U;
constexpr std::array<std::uint32_t, 4> kVvVramPlaneOffsets{
    0U, 16128U, 32256U, 48384U};

std::size_t ramBackingIndex(std::string_view id) {
    if (id == "VVVRAM") return 0U;
    if (id == "PROCWRK") return 1U;
    if (id == "PARTBUF") return 2U;
    throw Error("unknown PC-98 source RAM backing: " + std::string(id));
}

bool validHardwarePage(HardwarePage page) noexcept {
    return page == HardwarePage::Page0 || page == HardwarePage::Page1;
}

bool validRasterPage(const RetailBackgroundState& page) noexcept {
    return page.width == kPageWidth && page.height == kPageHeight &&
           page.indexedPixels.size() == kPagePixels &&
           page.alpha.size() == kPagePixels &&
           std::all_of(page.indexedPixels.begin(), page.indexedPixels.end(),
                       [](std::uint8_t index) { return index <= 15U; });
}

std::optional<std::int32_t> checkedAdd(std::int32_t left,
                                       std::int32_t right) noexcept {
    if ((right > 0 && left > std::numeric_limits<std::int32_t>::max() - right) ||
        (right < 0 && left < std::numeric_limits<std::int32_t>::min() - right)) {
        return std::nullopt;
    }
    return static_cast<std::int32_t>(left + right);
}

} // namespace

VideoRamBacking::VideoRamBacking(std::string id,
                                 std::size_t allocationBytes,
                                 std::uint8_t alignmentDisplacement)
    : id_(std::move(id)), alignmentDisplacement_(alignmentDisplacement),
      bytes_(allocationBytes, 0U) {
    if (id_.empty() || allocationBytes == 0U) {
        throw Error("PC-98 video RAM backing requires an ID and allocation");
    }
    if (alignmentDisplacement_ > kMaximumAlignmentDisplacement) {
        throw Error("PC-98 video RAM alignment displacement exceeds 240 bytes");
    }
}

std::uint8_t VideoRamBacking::readAlignedOffset(std::size_t offset) const {
    if (offset > bytes_.size() ||
        alignmentDisplacement_ > bytes_.size() - offset ||
        offset + alignmentDisplacement_ >= bytes_.size()) {
        throw Error("PC-98 video RAM read exceeds original allocation " + id_);
    }
    return bytes_[offset + alignmentDisplacement_];
}

void VideoRamBacking::writeAlignedOffset(std::size_t offset,
                                         std::uint8_t value) {
    if (offset > bytes_.size() ||
        alignmentDisplacement_ > bytes_.size() - offset ||
        offset + alignmentDisplacement_ >= bytes_.size()) {
        throw Error("PC-98 video RAM write exceeds original allocation " + id_);
    }
    bytes_[offset + alignmentDisplacement_] = value;
}

void VideoRamBacking::clear() noexcept {
    std::fill(bytes_.begin(), bytes_.end(), 0U);
}

VideoRamView::VideoRamView(std::shared_ptr<VideoRamBacking> backing,
                           std::string id, std::uint32_t baseOffset,
                           std::uint32_t strideBytes)
    : backing_(std::move(backing)), id_(std::move(id)),
      baseOffset_(baseOffset), strideBytes_(strideBytes) {
    if (!backing_ || id_.empty() || strideBytes_ == 0U) {
        throw Error("PC-98 video RAM view requires a backing, ID, and pitch");
    }
}

std::size_t VideoRamView::alignedOffset(std::uint32_t xBytes,
                                        std::uint32_t y) const {
    const auto offset = static_cast<std::uint64_t>(baseOffset_) +
                        static_cast<std::uint64_t>(y) * strideBytes_ + xBytes;
    const auto displacement = backing_->alignmentDisplacement();
    if (offset > std::numeric_limits<std::size_t>::max() ||
        offset + displacement >= backing_->allocationBytes()) {
        throw Error("PC-98 video RAM view exceeds original allocation " +
                    backing_->id() + " through " + id_);
    }
    return static_cast<std::size_t>(offset);
}

std::size_t VideoRamView::byteOffset(std::uint32_t xBytes,
                                     std::uint32_t y) const {
    return alignedOffset(xBytes, y) + backing_->alignmentDisplacement();
}

std::uint8_t VideoRamView::read(std::uint32_t xBytes,
                               std::uint32_t y) const {
    return backing_->readAlignedOffset(alignedOffset(xBytes, y));
}

void VideoRamView::write(std::uint32_t xBytes, std::uint32_t y,
                         std::uint8_t value) const {
    backing_->writeAlignedOffset(alignedOffset(xBytes, y), value);
}

void copyForwardPlanar(const std::array<VideoRamView, 4>& source,
                       const std::array<VideoRamView, 4>& destination,
                       std::uint32_t sourceXBytes, std::uint32_t sourceY,
                       std::uint32_t destinationXBytes,
                       std::uint32_t destinationY,
                       std::uint32_t widthBytes, std::uint32_t height) {
    for (std::uint32_t row = 0; row < height; ++row) {
        const auto sourceRow = static_cast<std::uint64_t>(sourceY) + row;
        const auto destinationRow = static_cast<std::uint64_t>(destinationY) + row;
        if (sourceRow > std::numeric_limits<std::uint32_t>::max() ||
            destinationRow > std::numeric_limits<std::uint32_t>::max() ||
            static_cast<std::uint64_t>(sourceXBytes) + widthBytes -
                (widthBytes != 0U ? 1U : 0U) >
                std::numeric_limits<std::uint32_t>::max() ||
            static_cast<std::uint64_t>(destinationXBytes) + widthBytes -
                (widthBytes != 0U ? 1U : 0U) >
                std::numeric_limits<std::uint32_t>::max()) {
            throw Error("PC-98 forward VRAM copy coordinate overflows");
        }
        for (std::size_t plane = 0; plane < source.size(); ++plane) {
            for (std::uint32_t byteX = 0; byteX < widthBytes; ++byteX) {
                const auto value = source[plane].read(
                    sourceXBytes + byteX, static_cast<std::uint32_t>(sourceRow));
                destination[plane].write(
                    destinationXBytes + byteX,
                    static_cast<std::uint32_t>(destinationRow), value);
            }
        }
    }
}

Pc98VideoState::Pc98VideoState(std::uint8_t vvramAlignmentDisplacement,
                               std::uint8_t procwrkAlignmentDisplacement,
                               std::uint8_t partbufAlignmentDisplacement)
    : ramBackings_{
          std::make_shared<VideoRamBacking>("VVVRAM", kVvVramBytes,
                                             vvramAlignmentDisplacement),
          std::make_shared<VideoRamBacking>("PROCWRK", kProcwrkBytes,
                                             procwrkAlignmentDisplacement),
          std::make_shared<VideoRamBacking>("PARTBUF", kPartbufBytes,
                                             partbufAlignmentDisplacement)} {
    reset();
}

void Pc98VideoState::reset() {
    for (auto& page : pages_) {
        page = RetailBackgroundState{};
        page.width = kPageWidth;
        page.height = kPageHeight;
        page.indexedPixels.assign(kPagePixels, 0U);
        page.alpha.assign(kPagePixels, 0U);
    }
    displayPage_ = HardwarePage::Page0;
    writePage_ = HardwarePage::Page0;
    revision_ = 0;
    for (const auto& backing : ramBackings_) backing->clear();
}

void Pc98VideoState::selectPages(HardwarePage displayPage,
                                 HardwarePage writePage) {
    if (!validHardwarePage(displayPage) || !validHardwarePage(writePage)) {
        throw Error("PC-98 video selector is outside hardware pages 0..1");
    }
    if (displayPage_ != displayPage || writePage_ != writePage) {
        displayPage_ = displayPage;
        writePage_ = writePage;
        ++revision_;
    }
}

std::size_t Pc98VideoState::pageIndex(HardwarePage page) noexcept {
    return static_cast<std::size_t>(page);
}

RetailBackgroundState& Pc98VideoState::legacyWritePage() noexcept {
    ++revision_;
    return pages_[pageIndex(writePage_)];
}

const RetailBackgroundState& Pc98VideoState::legacyWritePage() const noexcept {
    return pages_[pageIndex(writePage_)];
}

const RetailBackgroundState& Pc98VideoState::page(HardwarePage page) const {
    if (!validHardwarePage(page)) {
        throw Error("PC-98 video page selector is outside hardware pages 0..1");
    }
    return pages_[pageIndex(page)];
}

RetailBackgroundState Pc98VideoState::displaySurfaceSnapshot() const {
    return pages_[pageIndex(displayPage_)];
}

void Pc98VideoState::copyPage(HardwarePage source, HardwarePage destination) {
    if (!validHardwarePage(source) || !validHardwarePage(destination)) {
        throw Error("PC-98 video copy selector is outside hardware pages 0..1");
    }
    const auto& sourcePage = pages_[pageIndex(source)];
    auto& destinationPage = pages_[pageIndex(destination)];
    if (!validRasterPage(sourcePage) || !validRasterPage(destinationPage)) {
        throw Error("PC-98 full-page copy requires two complete 640x400 pages");
    }
    destinationPage.indexedPixels = sourcePage.indexedPixels;
    destinationPage.alpha = sourcePage.alpha;
    destinationPage.active = sourcePage.active;
    destinationPage.selectedBank = sourcePage.selectedBank;
    destinationPage.mode = sourcePage.mode;
    destinationPage.record = sourcePage.record;
    // P98F(1) copies the complete physical page. Its provenance follows the
    // source, while its presentation origin is the page origin rather than a
    // previous partial PTX destination on the destination page.
    destinationPage.destinationXBytes = 0;
    destinationPage.destinationY = 0;
    destinationPage.width = kPageWidth;
    destinationPage.height = kPageHeight;
    destinationPage.fullScreen = sourcePage.fullScreen;
    destinationPage.resource = sourcePage.resource;
    destinationPage.sourceScript = sourcePage.sourceScript;
    destinationPage.sourceLine = sourcePage.sourceLine;
    ++revision_;
}

Pc98VideoSnapshot Pc98VideoState::snapshot() const {
    return {displayPage_, writePage_, revision_};
}

VideoRamView Pc98VideoState::araPlaneView(Pc98Ara ara,
                                          std::uint8_t plane) const {
    if (plane > 3U) {
        throw Error("PC-98 ARA plane index is outside 0..3");
    }
    std::size_t backingIndex = 0U;
    std::uint32_t baseOffset = 0U;
    std::uint32_t strideBytes = 0U;
    switch (ara) {
    case Pc98Ara::Ara001:
        baseOffset = kVvVramPlaneOffsets[plane];
        strideBytes = 40U;
        break;
    case Pc98Ara::Ara002:
        baseOffset = kVvVramPlaneOffsets[plane];
        strideBytes = 42U;
        break;
    case Pc98Ara::Ara003:
        baseOffset = kVvVramPlaneOffsets[plane];
        strideBytes = 60U;
        break;
    case Pc98Ara::Ara004:
        baseOffset = kVvVramPlaneOffsets[plane];
        strideBytes = 56U;
        break;
    case Pc98Ara::Ara005:
        strideBytes = 60U;
        break;
    case Pc98Ara::Ara006:
        strideBytes = 40U;
        break;
    case Pc98Ara::Ara007:
        backingIndex = 1U;
        strideBytes = 40U;
        break;
    case Pc98Ara::Ara008:
        backingIndex = 2U;
        strideBytes = 40U;
        break;
    case Pc98Ara::Ara009:
        strideBytes = 47U;
        break;
    default:
        throw Error("unknown PC-98 ARA view");
    }
    return VideoRamView(ramBackings_[backingIndex],
                        "ARA00" + std::to_string(static_cast<unsigned>(ara)) +
                            ".PLANE" + std::to_string(plane),
                        baseOffset, strideBytes);
}

std::array<VideoRamView, 4> Pc98VideoState::araPlaneViews(Pc98Ara ara) const {
    return {araPlaneView(ara, 0), araPlaneView(ara, 1),
            araPlaneView(ara, 2), araPlaneView(ara, 3)};
}

std::shared_ptr<VideoRamBacking> Pc98VideoState::videoRamBacking(
    std::string_view id) {
    return ramBackings_[ramBackingIndex(id)];
}

std::shared_ptr<const VideoRamBacking> Pc98VideoState::videoRamBacking(
    std::string_view id) const {
    return ramBackings_[ramBackingIndex(id)];
}

std::optional<GraphPixelPoint> toGraphPixelPoint(GraphBytePoint point) noexcept {
    constexpr auto kScale = std::int32_t{8};
    constexpr auto kMaximum = std::numeric_limits<std::int32_t>::max() / kScale;
    constexpr auto kMinimum = std::numeric_limits<std::int32_t>::min() / kScale;
    if (point.xBytes < kMinimum || point.xBytes > kMaximum) {
        return std::nullopt;
    }
    return GraphPixelPoint{static_cast<std::int32_t>(point.xBytes * kScale),
                           point.yScanline};
}

std::optional<GraphBytePoint> resolveGraphDestination(
    DestinationMode mode, GraphBytePoint caller,
    GraphBytePoint partHeader) noexcept {
    switch (mode) {
    case DestinationMode::CallerAbsolute:
        return caller;
    case DestinationMode::CallerPlusPartHeader: {
        const auto x = checkedAdd(caller.xBytes, partHeader.xBytes);
        const auto y = checkedAdd(caller.yScanline, partHeader.yScanline);
        if (!x || !y) return std::nullopt;
        return GraphBytePoint{*x, *y};
    }
    }
    return std::nullopt;
}

std::optional<GraphByteRect> cropGraphSource(
    GraphByteRect bounds, GraphByteRect localCrop) noexcept {
    if (bounds.widthBytes <= 0 || bounds.heightScanlines <= 0 ||
        localCrop.origin.xBytes < 0 || localCrop.origin.yScanline < 0 ||
        localCrop.widthBytes <= 0 || localCrop.heightScanlines <= 0) {
        return std::nullopt;
    }
    const auto cropRight = checkedAdd(localCrop.origin.xBytes,
                                      localCrop.widthBytes);
    const auto cropBottom = checkedAdd(localCrop.origin.yScanline,
                                       localCrop.heightScanlines);
    if (!cropRight || !cropBottom || *cropRight > bounds.widthBytes ||
        *cropBottom > bounds.heightScanlines) {
        return std::nullopt;
    }
    const auto sourceX = checkedAdd(bounds.origin.xBytes,
                                    localCrop.origin.xBytes);
    const auto sourceY = checkedAdd(bounds.origin.yScanline,
                                    localCrop.origin.yScanline);
    if (!sourceX || !sourceY ||
        !checkedAdd(*sourceX, localCrop.widthBytes) ||
        !checkedAdd(*sourceY, localCrop.heightScanlines)) {
        return std::nullopt;
    }
    return GraphByteRect{{*sourceX, *sourceY}, localCrop.widthBytes,
                         localCrop.heightScanlines};
}

std::optional<GraphByteCropPlacement> placeGraphCrop(
    GraphByteRect bounds, GraphByteRect localCrop,
    GraphBytePoint destination) noexcept {
    const auto source = cropGraphSource(bounds, localCrop);
    if (!source) return std::nullopt;
    return GraphByteCropPlacement{*source, destination};
}

std::optional<std::int32_t> inclusiveGraphExtent(
    std::int32_t start, std::int32_t end) noexcept {
    if (end < start) return std::nullopt;
    const auto extent = static_cast<std::int64_t>(end) -
                        static_cast<std::int64_t>(start) + 1;
    if (extent > std::numeric_limits<std::int32_t>::max()) {
        return std::nullopt;
    }
    return static_cast<std::int32_t>(extent);
}

} // namespace pm2
