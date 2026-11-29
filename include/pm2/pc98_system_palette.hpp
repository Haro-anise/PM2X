#pragma once

#include "pm2/pc98_resource_catalog.hpp"

#include <array>

namespace pm2 {

// The PC-98 executable embeds PALET.PT1 as resident parts bank 101. The
// source's PALET_SET/PALET_SETONLY natives select records from this bank.
const std::array<Pc98PaletteTable, 16>& pc98ResidentPaletteBank();

} // namespace pm2
