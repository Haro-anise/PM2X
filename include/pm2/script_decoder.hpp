#pragma once

#include <cstdint>
#include <span>
#include <vector>

namespace pm2 {

enum class ScriptPlatform {
    Pc98Japanese,
};

struct ScriptDecodeResult {
    std::vector<std::uint8_t> bytes;
    bool wasPacked{};
};

class Pc98PackedScriptDecoder {
public:
    static bool looksPacked(std::span<const std::uint8_t> input);
    static ScriptDecodeResult decode(
        std::span<const std::uint8_t> input,
        ScriptPlatform platform = ScriptPlatform::Pc98Japanese);

private:
    static std::vector<std::uint8_t> removePackingKey(std::span<const std::uint8_t> input);
    static std::vector<std::uint8_t> unpless(std::span<const std::uint8_t> input);
    static std::vector<std::uint8_t> restoreHiragana(std::span<const std::uint8_t> input);
    static std::vector<std::uint8_t> restoreHalfwidthKana(std::span<const std::uint8_t> input);
};

} // namespace pm2
