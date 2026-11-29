#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace pm2 {

struct Pc98FarAddress {
    std::uint16_t segment{};
    std::uint16_t offset{};
};

class Pc98GuestBuffers {
public:
    static constexpr std::uint16_t kVisualTextSegment = 0xD600;
    static constexpr std::uint16_t kVisualTextStartOffset = 0x8024;
    static constexpr std::size_t kSegmentBytes = 1U << 16U;
    static constexpr std::size_t kSourceTextSegmentEnd = 65500U;
    static constexpr std::size_t kVisualTextCapacity =
        kSourceTextSegmentEnd - kVisualTextStartOffset;

    void clear() noexcept;
    void resetVisualText();
    void mapVisualText(std::string_view text);
    void restoreVisualTextWriteOffset(std::int32_t offset);
    void appendVisualTextString(std::string_view text);
    void copyEditorWorkToVisualText(std::string_view transformed);
    [[nodiscard]] std::string appendVisualTextBuffer(
        std::string_view source, std::string_view girlName,
        std::string_view familyName);
    [[nodiscard]] Pc98FarAddress visualTextAddress() const noexcept;
    [[nodiscard]] std::uint16_t visualTextWriteOffset() const noexcept;
    [[nodiscard]] std::optional<std::uint8_t> visualTextByteAt(
        std::int32_t segment, std::int32_t offset) const;
    [[nodiscard]] std::optional<std::string> visualTextAt(
        std::int32_t segment, std::int32_t offset) const;

private:
    void ensureVisualTextInitialized();
    void writeVisualTextByte(std::uint8_t value);
    void writeVisualTextTerminator();

    std::vector<std::uint8_t> visualTextBytes_;
    bool visualTextMapped_{};
    std::uint16_t visualTextWriteOffset_{kVisualTextStartOffset};
};

} // namespace pm2
