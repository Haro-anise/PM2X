#pragma once

#include "pm2/pmbasic_ir.hpp"

#include <cstdint>
#include <span>
#include <string>

namespace pm2 {

class PmBasicParser {
public:
    static PmScript parse(std::string scriptName,
                          std::span<const std::uint8_t> source,
                          ScriptPlatform platform);
    static std::vector<std::vector<PmToken>> callArguments(
        const std::vector<PmToken>& tokens, std::size_t leftParen,
        ScriptPlatform platform);
};

} // namespace pm2
