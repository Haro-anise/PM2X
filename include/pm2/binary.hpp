#pragma once

#include "pm2/error.hpp"

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>

namespace pm2 {

inline std::uint16_t readLe16(std::span<const std::uint8_t> data,
                              std::size_t offset,
                              const std::string& context = "binary data") {
    if (offset > data.size() || data.size() - offset < 2) {
        throw Error(context + ": truncated 16-bit value at offset " +
                    std::to_string(offset));
    }
    return static_cast<std::uint16_t>(data[offset]) |
           static_cast<std::uint16_t>(data[offset + 1] << 8U);
}

inline std::uint32_t readLe32(std::span<const std::uint8_t> data,
                              std::size_t offset,
                              const std::string& context = "binary data") {
    if (offset > data.size() || data.size() - offset < 4) {
        throw Error(context + ": truncated 32-bit value at offset " +
                    std::to_string(offset));
    }
    return static_cast<std::uint32_t>(data[offset]) |
           (static_cast<std::uint32_t>(data[offset + 1]) << 8U) |
           (static_cast<std::uint32_t>(data[offset + 2]) << 16U) |
           (static_cast<std::uint32_t>(data[offset + 3]) << 24U);
}

} // namespace pm2

