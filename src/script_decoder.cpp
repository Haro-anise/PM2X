#include "pm2/script_decoder.hpp"

#include "pm2/binary.hpp"
#include "pm2/error.hpp"

#include <array>
#include <limits>

namespace pm2 {

bool Pc98PackedScriptDecoder::looksPacked(std::span<const std::uint8_t> input) {
    return input.size() >= 4 && input[0] == 0x01U && input[1] == 0x04U;
}

ScriptDecodeResult Pc98PackedScriptDecoder::decode(std::span<const std::uint8_t> input,
                                                   ScriptPlatform /*platform*/) {
    if (!looksPacked(input)) {
        return {{input.begin(), input.end()}, false};
    }
    auto keyed = removePackingKey(input.subspan(2));
    auto stage1 = unpless(keyed);

    auto stage2 = restoreHiragana(stage1);
    return {restoreHalfwidthKana(stage2), true};
}

std::vector<std::uint8_t>
Pc98PackedScriptDecoder::removePackingKey(std::span<const std::uint8_t> input) {
    // This routine is redacted from the public BBUNLOCK.ASM, but is present in
    // the supplied original PM2.EXE immediately before C1BUNPLE. The 8086 code
    // cycles over this table and performs SUB ES:[BX], AL.
    constexpr std::array<std::uint8_t, 6> key{
        0x13U, 0xa2U, 0xb4U, 0x6cU, 0x79U, 0x4cU,
    };
    std::vector<std::uint8_t> output;
    output.reserve(input.size());
    for (std::size_t i = 0; i < input.size(); ++i) {
        output.push_back(static_cast<std::uint8_t>(input[i] - key[i % key.size()]));
    }
    return output;
}

std::vector<std::uint8_t>
Pc98PackedScriptDecoder::unpless(std::span<const std::uint8_t> input) {
    constexpr std::size_t maxOutput = 16U * 1024U * 1024U;
    std::vector<std::uint8_t> output;
    std::size_t cursor = 0;
    bool sawEnd = false;
    while (cursor < input.size()) {
        const auto descriptor = readLe16(input, cursor, "packed PM-BASIC stream");
        cursor += 2;
        if (descriptor == 0) {
            sawEnd = true;
            break;
        }
        const auto words = static_cast<std::size_t>(descriptor & 0x7fffU);
        if (words > maxOutput / 2U) {
            throw Error("packed PM-BASIC run exceeds safety limit");
        }
        const auto bytes = words * 2U;
        if ((descriptor & 0x8000U) == 0) {
            if (cursor > input.size() || bytes > input.size() - cursor) {
                throw Error("packed PM-BASIC literal run is truncated");
            }
            if (output.size() > maxOutput - bytes) {
                throw Error("packed PM-BASIC output exceeds safety limit");
            }
            output.insert(output.end(), input.begin() + static_cast<std::ptrdiff_t>(cursor),
                          input.begin() + static_cast<std::ptrdiff_t>(cursor + bytes));
            cursor += bytes;
            continue;
        }

        const auto distance = static_cast<std::size_t>(
            readLe16(input, cursor, "packed PM-BASIC copy run"));
        cursor += 2;
        if (distance == 0 || distance > output.size()) {
            throw Error("packed PM-BASIC copy distance is outside decoded output");
        }
        if (output.size() > maxOutput - bytes) {
            throw Error("packed PM-BASIC output exceeds safety limit");
        }
        for (std::size_t i = 0; i < bytes; ++i) {
            output.push_back(output[output.size() - distance]);
        }
    }
    if (!sawEnd) {
        throw Error("packed PM-BASIC stream has no zero terminator");
    }
    return output;
}

std::vector<std::uint8_t>
Pc98PackedScriptDecoder::restoreHiragana(std::span<const std::uint8_t> input) {
    std::vector<std::uint8_t> output;
    output.reserve(input.size() + input.size() / 4U);
    for (std::size_t i = 0; i < input.size(); ++i) {
        const auto byte = input[i];
        if (byte == 0x0cU) {
            output.push_back('\r');
            output.push_back('\n');
        } else if (byte == 0x0bU) {
            output.push_back(0x1aU);
            break;
        } else if ((byte >= 0x81U && byte <= 0x9fU) ||
                   (byte >= 0xe0U && byte <= 0xfcU)) {
            if (i + 1 >= input.size()) {
                throw Error("packed PM-BASIC ends inside a Shift-JIS character");
            }
            output.push_back(byte);
            output.push_back(input[++i]);
        } else if (byte >= 0xa0U && byte <= 0xdfU) {
            output.push_back(0x82U);
            output.push_back(static_cast<std::uint8_t>(byte - 1U));
        } else if (byte >= 0x0dU && byte <= 0x1fU) {
            output.push_back(0x82U);
            output.push_back(static_cast<std::uint8_t>(byte + 0xd2U));
        } else {
            output.push_back(byte);
        }
    }
    return output;
}

std::vector<std::uint8_t>
Pc98PackedScriptDecoder::restoreHalfwidthKana(std::span<const std::uint8_t> input) {
    std::vector<std::uint8_t> output;
    output.reserve(input.size());
    bool kana = false;
    for (const auto byte : input) {
        if (byte == 0x1aU) {
            output.push_back(byte);
            break;
        }
        if (byte == 0x02U) {
            kana = true;
        } else if (byte == 0x03U) {
            kana = false;
        } else {
            output.push_back(kana ? static_cast<std::uint8_t>(byte + 0x80U) : byte);
        }
    }
    return output;
}

} // namespace pm2
