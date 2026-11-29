#pragma once

#include "pm2/framebuffer.hpp"
#include "pm2/pc98_script_session.hpp"

#include <string>

namespace pm2 {

// Colorizes the already-composed PC-98 640x400 indexed page with its currently
// selected source palette.
bool render_pc98_source_page(const RetailBackgroundState& page,
                             const RetailPaletteState& palettes,
                             Image& output, std::string& error);

} // namespace pm2
