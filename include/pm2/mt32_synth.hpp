#pragma once

#include "pm2/mmd_player.hpp"

#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <vector>

namespace pm2 {

bool mt32MmdBackendReady(std::span<const std::uint8_t> initMmd,
                         int sampleRate, std::string& error);

// Plays INITMT's MMD SysEx sequence into the same Munt synth instance once before
// streaming the selected retail song. ROM images remain user supplied.
std::unique_ptr<MmdPcmStream> createMt32MmdDevice(
    std::span<const std::uint8_t> initMmd,
    int sampleRate, std::string& error);

} // namespace pm2
