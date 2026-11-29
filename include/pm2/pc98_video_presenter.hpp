#pragma once

#include "pm2/framebuffer.hpp"
#include "pm2/pc98_resource_catalog.hpp"
#include "pm2/pc98_video_state.hpp"

#include <string>

namespace pm2 {

// Presents a fully composed PC-98 page at the host raster origin. Placement
// metadata describes the last source command and is not a page transform.
class Pc98VideoPresenter {
public:
    static bool renderSourcePage(const RetailBackgroundState& page,
                                 const Pc98PaletteTable& palette,
                                 Image& output, std::string& error);

    static bool drawSourcePageAtOrigin(const RetailBackgroundState& page,
                                       const Pc98PaletteTable& palette,
                                       Image& frame, std::string& error);

    // Place a fully composed PC-98 640x400 raster in the centered active-line
    // aperture used by NP2kai's 640x480 host capture.
    static bool centerPc98RasterInHostCanvas(Image& frame, std::string& error);
};

} // namespace pm2
