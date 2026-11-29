#pragma once

#include "pm2/musha_presentation.hpp"
#include "pm2/pc98_video_state.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace pm2 {

class Pc98VideoMusha {
public:
    // Produce source palette indices using the VIEWMAP tile/mask rules.
    // The result is a 640x480 host raster whose populated source viewport is
    // copied into the selected 640x400 hardware page by rasterizeViewport.
    static bool rasterizeIndexedFrame(const MushaPresentationState& state,
                                      std::vector<std::uint8_t>& indices,
                                      std::string& error);

    // Replace only MAP/GIRL tile cells in VIEWMAP's source rectangle. Pixels
    // outside mapped cells (including PROFILE HUD, text, and frame art) remain
    // owned by the surrounding source commands.
    static bool rasterizeViewport(RetailBackgroundState& target,
                                  const MushaPresentationState& state,
                                  std::string_view sourceScript,
                                  std::size_t sourceLine,
                                  std::string& error);
};

} // namespace pm2
