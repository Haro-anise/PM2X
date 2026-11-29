#include "pm2/pc98_ending_editor.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <stdexcept>

namespace pm2 {
namespace {

constexpr std::array<std::array<std::uint8_t, 2>, 4> kKinsokuPairs{{
    {{0x81U, 0x44U}}, {{0x81U, 0x41U}},
    {{0x81U, 0x69U}}, {{0x81U, 0x45U}},
}};

bool isKinsokuPair(std::string_view source, std::size_t offset,
                   std::size_t sourceEnd) {
    if (sourceEnd - offset < 2U) return false;
    const auto first = static_cast<std::uint8_t>(source[offset]);
    const auto second = static_cast<std::uint8_t>(source[offset + 1U]);
    return std::any_of(kKinsokuPairs.begin(), kKinsokuPairs.end(),
                       [first, second](const auto& pair) {
                           return pair[0] == first && pair[1] == second;
                       });
}

} // namespace

std::string transformPc98EndingEditorText(std::string_view source,
                                           std::uint16_t widthWord,
                                           Pc98EndingEditorMode mode) {
    if (mode != Pc98EndingEditorMode::Center &&
        mode != Pc98EndingEditorMode::RightCut) {
        throw std::invalid_argument("unknown PC-98 ending editor mode");
    }

    const auto signedWidth = (widthWord & 0x8000U) != 0U
                                 ? static_cast<std::int32_t>(widthWord) - 0x10000
                                 : static_cast<std::int32_t>(widthWord);
    const auto width = static_cast<std::size_t>(
        std::clamp(signedWidth, 2, 80));
    const auto nul = source.find('\0');
    const auto sourceEnd = nul == std::string_view::npos ? source.size() : nul;

    std::string output;
    std::size_t cursor = 0;
    while (cursor < sourceEnd) {
        const auto outputLineStart = output.size();
        std::size_t lineLength = 0;
        while (cursor < sourceEnd && lineLength < width) {
            const auto byte = static_cast<std::uint8_t>(source[cursor]);
            if (byte < 0x20U) break;
            output.push_back(source[cursor]);
            ++cursor;
            ++lineLength;
        }

        if (isKinsokuPair(source, cursor, sourceEnd)) {
            output.append(source.data() + cursor, 2U);
            cursor += 2U;
            lineLength += 2U;
        }

        if (mode == Pc98EndingEditorMode::Center && lineLength != 0U &&
            lineLength <= width) {
            const auto padding = (width - lineLength) / 2U;
            output.insert(outputLineStart, padding, ' ');
        }

        if (cursor >= sourceEnd) break;

        const auto control = static_cast<std::uint8_t>(source[cursor]);
        if (control == '\r') {
            cursor += std::min<std::size_t>(2U, sourceEnd - cursor);
            output.append("\r\n");
        } else if (control == '\t') {
            ++cursor;
            output.append("\r\n");
        } else if (control < 0x20U) {
            throw std::invalid_argument(
                "unsupported control byte in PC-98 editor text");
        } else {
            output.append("\r\n");
        }
    }
    return output;
}

std::uint16_t countPc98EndingEditorLines(std::string_view source) {
    std::uint16_t lineCount = 0;
    std::uint16_t byteCount = 0;
    for (std::size_t cursor = 0; cursor < source.size(); ++cursor) {
        const auto byte = static_cast<std::uint8_t>(source[cursor]);
        if (byte == 0U) break;

        byteCount = static_cast<std::uint16_t>(byteCount + 1U);
        if (byte == '\r') {
            lineCount = static_cast<std::uint16_t>(lineCount + 1U);
            byteCount = 0;
            if (cursor + 1U < source.size()) ++cursor;
        }
    }
    if (byteCount != 0U) {
        lineCount = static_cast<std::uint16_t>(lineCount + 1U);
    }
    return lineCount;
}

} // namespace pm2
