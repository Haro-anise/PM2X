#pragma once

#include "pm2/pc98_indexed_surface.hpp"
#include "pm2/pc98_video_state.hpp"
#include "pm2/pt1.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <utility>

namespace pm2 {

enum class Pc98PutOperation : std::uint8_t { Replace, Or, MaskAndOr, MaskAnd };

struct Pc98VideoPoint {
    std::int32_t xPixels{};
    std::int32_t yScanline{};
};

struct Pc98PutRequest {
    Pc98PixelRect source;
    Pc98VideoPoint destination;
    Pc98PutOperation operation{Pc98PutOperation::Replace};
    std::uint8_t planeSelection{0x0fU};
    // PT1/VRAM PUT routines address planar memory linearly. A source byte
    // beyond the right edge can therefore continue at the next scanline.
    bool planarLinearAddressing{};
};

// A live pointer to one raw PARTST-compatible record in the shared PARTBUF
// allocation. Each read reparses the current header and payload bytes.
class CapturedVram {
public:
    CapturedVram(VideoRamView bytes, std::uint32_t offset,
                 std::uint32_t allocationBytes)
        : bytes_(std::move(bytes)), offset_(offset),
          allocationBytes_(allocationBytes) {}

    std::uint32_t offset() const noexcept { return offset_; }
    std::uint32_t allocationBytes() const noexcept { return allocationBytes_; }
    Pt1Part readCurrent() const;

private:
    VideoRamView bytes_;
    std::uint32_t offset_{};
    std::uint32_t allocationBytes_{};
};

class Pc98VideoCommands {
public:
    static std::size_t put(RetailBackgroundState& target, const Pt1Part& image,
                           const Pt1Part* mask, const Pc98PutRequest& request,
                           std::span<const std::uint8_t> sourceAlpha = {});

    static CapturedVram capture(Pc98VideoState& video,
                                HardwarePage sourcePage,
                                std::uint32_t destinationOffset,
                                Pc98ByteRect source);
    static CapturedVram capture(Pc98VideoState& video,
                                const RetailBackgroundState& sourceSurface,
                                std::uint32_t destinationOffset,
                                Pc98ByteRect source);
    static CapturedVram locate(Pc98VideoState& video,
                               std::uint32_t offset,
                               std::uint32_t allocationBytes);

    static void copyRect(const RetailBackgroundState& source,
                         RetailBackgroundState& destination,
                         Pc98ByteRect sourceRect, Pc98ByteX destinationX,
                         std::uint32_t destinationY);
    static void copyPage(Pc98VideoState& video, HardwarePage source,
                         HardwarePage destination);
    static void selectPages(Pc98VideoState& video, HardwarePage display,
                            HardwarePage write);
};

} // namespace pm2
