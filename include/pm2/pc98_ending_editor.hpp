#pragma once

#include <cstdint>
#include <string>
#include <string_view>

namespace pm2 {

enum class Pc98EndingEditorMode : std::uint8_t {
    Center,
    RightCut,
};

[[nodiscard]] std::string transformPc98EndingEditorText(
    std::string_view source, std::uint16_t widthWord,
    Pc98EndingEditorMode mode);
[[nodiscard]] std::uint16_t countPc98EndingEditorLines(
    std::string_view source);

} // namespace pm2
