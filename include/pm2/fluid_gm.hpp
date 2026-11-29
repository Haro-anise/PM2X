#pragma once

#include "pm2/mmd_player.hpp"

#include <cstdint>
#include <memory>
#include <filesystem>
#include <span>
#include <string>
#include <vector>

namespace pm2 {

bool gmMmdBackendReady(const std::filesystem::path& soundFont,
                       std::span<const std::uint8_t> initMmd,
                       int sampleRate, std::string& error);

// Plays the retail INITGM MMD event stream into FluidSynth once before streaming
// the selected retail MMD song. The SF2 remains user supplied.
std::unique_ptr<MmdPcmStream> createGmMmdDevice(
    std::span<const std::uint8_t> initMmd,
    const std::filesystem::path& soundFont,
    int sampleRate, std::string& error);

} // namespace pm2
