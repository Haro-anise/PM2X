#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>

namespace pm2 {
// Platform output stage only: leave the source FM/MIDI mixer unchanged.
// Four times the original nominal PCM amplitude (+12.04 dB) for quiet speakers.
inline int r36sOutputGainPercent(int volumePercent) noexcept {
    const int volume = std::clamp(volumePercent, 0, 100);
    return static_cast<int>(std::lround(40.0 * std::sqrt(static_cast<double>(volume))));
}
inline std::int16_t r36sOutputSample(std::int16_t sample, int gainPercent) noexcept {
    const int scaled = static_cast<int>(sample) * std::clamp(gainPercent, 0, 400) / 100;
    const int magnitude = scaled < 0 ? -scaled : scaled;
    // Smooth, monotonic soft knee. Preserve all quiet samples' linear gain;
    // asymptotically approach full-scale instead of hard clipping or wrapping.
    constexpr int knee = 24576;
    constexpr int headroom = 32767 - knee;
    const int excess = std::max(0, magnitude - knee);
    const int limited = excess == 0 ? magnitude :
        knee + static_cast<int>(static_cast<std::int64_t>(headroom) * excess / (headroom + excess));
    return static_cast<std::int16_t>(scaled < 0 ? -limited : limited);
}
} // namespace pm2
