#pragma once

#include <cstdint>
#include <span>

namespace pm2 {

// PC-98 PATTAN.ASM embeds ICON88.INC as a ten-record PT1 bank.
std::span<const std::uint8_t> pc98Icon88Pt1Bytes() noexcept;

} // namespace pm2
