#include "pm2/pc98_guest_buffers.hpp"

#include <algorithm>
#include <stdexcept>

namespace pm2 {

void Pc98GuestBuffers::clear() noexcept {
    visualTextBytes_.clear();
    visualTextMapped_ = false;
    visualTextWriteOffset_ = kVisualTextStartOffset;
}

void Pc98GuestBuffers::resetVisualText() {
    visualTextBytes_.resize(kSegmentBytes, 0);
    visualTextMapped_ = true;
    visualTextWriteOffset_ = kVisualTextStartOffset;
    writeVisualTextTerminator();
}

void Pc98GuestBuffers::mapVisualText(std::string_view text) {
    constexpr std::size_t maxText = kVisualTextCapacity - 2U;
    if (text.size() > maxText || text.find('\0') != std::string_view::npos) {
        throw std::invalid_argument(
            "visual text exceeds the parent guest segment bounds");
    }
    resetVisualText();
    appendVisualTextString(text);
}

void Pc98GuestBuffers::restoreVisualTextWriteOffset(std::int32_t offset) {
    if (!visualTextMapped_ || offset < kVisualTextStartOffset ||
        offset > static_cast<std::int32_t>(kSourceTextSegmentEnd - 2U)) {
        throw std::invalid_argument("invalid visual text write offset");
    }
    visualTextWriteOffset_ = static_cast<std::uint16_t>(offset);
}

void Pc98GuestBuffers::appendVisualTextString(std::string_view text) {
    if (text.find('\0') != std::string_view::npos) {
        throw std::invalid_argument(
            "visual text string contains an embedded terminator");
    }
    ensureVisualTextInitialized();
    const auto remaining = kSourceTextSegmentEnd - visualTextWriteOffset_;
    if (remaining < 2U || text.size() > remaining - 2U) {
        throw std::invalid_argument(
            "visual text exceeds the parent guest segment bounds");
    }

    std::copy(text.begin(), text.end(),
              visualTextBytes_.begin() + visualTextWriteOffset_);
    visualTextWriteOffset_ = static_cast<std::uint16_t>(
        visualTextWriteOffset_ + text.size());
    writeVisualTextTerminator();
}

void Pc98GuestBuffers::copyEditorWorkToVisualText(
    std::string_view transformed) {
    constexpr std::size_t workOffset =
        static_cast<std::size_t>(kVisualTextStartOffset) + 8192U;
    constexpr std::size_t terminatorBytes = 2U;
    if (!visualTextMapped_ || visualTextBytes_.size() < kSegmentBytes) {
        throw std::invalid_argument(
            "editor work copy requires a mapped parent visual-text segment");
    }
    if (transformed.find('\0') != std::string_view::npos) {
        throw std::invalid_argument(
            "editor work text contains an embedded terminator");
    }
    if (workOffset > kSourceTextSegmentEnd ||
        kSourceTextSegmentEnd - workOffset < terminatorBytes ||
        transformed.size() >
            kSourceTextSegmentEnd - workOffset - terminatorBytes) {
        throw std::invalid_argument(
            "editor work text exceeds the parent guest segment bounds");
    }

    const auto workEnd = workOffset + transformed.size();
    std::copy(transformed.begin(), transformed.end(),
              visualTextBytes_.begin() + workOffset);
    visualTextBytes_[workEnd] = 0U;
    visualTextBytes_[workEnd + 1U] = 0U;

    const auto copyLength = transformed.size() + terminatorBytes;
    for (std::size_t index = 0; index < copyLength; ++index) {
        visualTextBytes_[static_cast<std::size_t>(kVisualTextStartOffset) +
                         index] = visualTextBytes_[workOffset + index];
    }
}

std::string Pc98GuestBuffers::appendVisualTextBuffer(
    std::string_view source, std::string_view girlName,
    std::string_view familyName) {
    ensureVisualTextInitialized();
    std::string appended;
    std::size_t sourceOffset = 0;
    if (!source.empty() && source.front() == '\r') {
        sourceOffset = std::min<std::size_t>(2U, source.size());
    }

    const auto appendName = [this, &appended](std::string_view name) {
        const auto terminator = name.find('\0');
        if (terminator != std::string_view::npos) {
            name = name.substr(0, terminator);
        }
        appendVisualTextString(name);
        appended.append(name);
    };
    const auto isShiftJisLead = [](std::uint8_t value) {
        return (value >= 0x81U && value <= 0x9FU) ||
               (value >= 0xE0U && value <= 0xFCU);
    };

    while (sourceOffset < source.size()) {
        const auto low = static_cast<std::uint8_t>(source[sourceOffset]);
        if (low == 0U) break;
        const auto high = sourceOffset + 1U < source.size()
                              ? static_cast<std::uint8_t>(source[sourceOffset + 1U])
                              : 0U;

        if (isShiftJisLead(low)) {
            if (sourceOffset + 1U >= source.size()) break;
            if (kSourceTextSegmentEnd - visualTextWriteOffset_ < 2U) {
                throw std::invalid_argument(
                    "visual text exceeds the parent guest segment bounds");
            }
            writeVisualTextByte(low);
            writeVisualTextByte(high);
            appended.push_back(static_cast<char>(low));
            appended.push_back(static_cast<char>(high));
            sourceOffset += 2U;
            continue;
        }

        if (low == '\r') {
            if (high != '\n') break;
            if (kSourceTextSegmentEnd - visualTextWriteOffset_ < 2U) {
                throw std::invalid_argument(
                    "visual text exceeds the parent guest segment bounds");
            }
            writeVisualTextByte(low);
            writeVisualTextByte(high);
            appended.append("\r\n");
            sourceOffset += 2U;
            continue;
        }

        if (low == '@') {
            if (high == '@') {
                writeVisualTextTerminator();
                return appended;
            }
            if (sourceOffset + 1U >= source.size()) break;
            if (high == 'R') appendName(girlName);
            else if (high == 'F') appendName(familyName);
            sourceOffset += 2U;
            continue;
        }

        if (low == '\t') {
            ++sourceOffset;
            continue;
        }

        writeVisualTextByte(low);
        appended.push_back(static_cast<char>(low));
        ++sourceOffset;
    }
    return appended;
}

void Pc98GuestBuffers::ensureVisualTextInitialized() {
    if (!visualTextMapped_) resetVisualText();
}

void Pc98GuestBuffers::writeVisualTextByte(std::uint8_t value) {
    if (visualTextWriteOffset_ >= kSourceTextSegmentEnd) {
        throw std::invalid_argument(
            "visual text exceeds the parent guest segment bounds");
    }
    visualTextBytes_[visualTextWriteOffset_] = value;
    ++visualTextWriteOffset_;
}

void Pc98GuestBuffers::writeVisualTextTerminator() {
    if (kSourceTextSegmentEnd - visualTextWriteOffset_ < 2U) {
        throw std::invalid_argument(
            "visual text has no room for its source WORD terminator");
    }
    visualTextBytes_[visualTextWriteOffset_] = 0;
    visualTextBytes_[visualTextWriteOffset_ + 1U] = 0;
}

Pc98FarAddress Pc98GuestBuffers::visualTextAddress() const noexcept {
    return {kVisualTextSegment, kVisualTextStartOffset};
}

std::uint16_t Pc98GuestBuffers::visualTextWriteOffset() const noexcept {
    return visualTextWriteOffset_;
}

std::optional<std::uint8_t> Pc98GuestBuffers::visualTextByteAt(
    std::int32_t segment, std::int32_t offset) const {
    const auto segmentWord = static_cast<std::uint16_t>(segment);
    const auto offsetWord = static_cast<std::uint16_t>(offset);
    if (!visualTextMapped_ || segmentWord != kVisualTextSegment ||
        offsetWord >= visualTextBytes_.size()) {
        return std::nullopt;
    }
    return visualTextBytes_[offsetWord];
}

std::optional<std::string> Pc98GuestBuffers::visualTextAt(
    std::int32_t segment, std::int32_t offset) const {
    const auto segmentWord = static_cast<std::uint16_t>(segment);
    const auto offsetWord = static_cast<std::uint16_t>(offset);
    if (!visualTextMapped_ || segmentWord != kVisualTextSegment ||
        offsetWord < kVisualTextStartOffset ||
        offsetWord > visualTextWriteOffset_ ||
        offsetWord >= kSourceTextSegmentEnd) {
        return std::nullopt;
    }
    for (std::size_t cursor = offsetWord;
         cursor + 1U < kSourceTextSegmentEnd; ++cursor) {
        if (visualTextBytes_[cursor] == 0U &&
            visualTextBytes_[cursor + 1U] == 0U) {
            const auto first = visualTextBytes_.begin() + offsetWord;
            const auto end = visualTextBytes_.begin() + cursor;
            return std::string(first, end);
        }
    }
    return std::nullopt;
}

} // namespace pm2
