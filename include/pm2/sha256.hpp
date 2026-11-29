#pragma once

#include <cstdint>
#include <filesystem>
#include <span>
#include <string>

namespace pm2 {

std::string sha256(std::span<const std::uint8_t> bytes);
std::string sha256File(const std::filesystem::path& path);

} // namespace pm2

