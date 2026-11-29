#pragma once

#include <cstdint>
#include <stdexcept>
#include <string_view>

namespace pm2 {

// KOSO10/MAINLP.ASM VRM_IMAGE_CHK, VRMPRINT_LIN:
// Sample exactly two *packed one-bit VRAM bytes* on each of 16 rows,
// with a 60-byte source pitch. Convert the PM2X indexed raster back to
// the original bits first: 15 is white (bit 1), 0 is ink (bit 0).
// The source compares an entire byte with FFh and 00h, not individual pixels.
inline std::uint8_t endingPackedMonoByte(std::string_view indexed,
                                        int width, int xByte, int y) {
    if (width <= 0 || width % 8 != 0 || xByte < 0 ||
        xByte >= width / 8 || y < 0 ||
        static_cast<std::size_t>(y + 1) * static_cast<std::size_t>(width) > indexed.size()) {
        throw std::out_of_range("VRM_IMAGE_CHK source byte outside ARA005");
    }
    const auto start = static_cast<std::size_t>(y) * static_cast<std::size_t>(width) +
                       static_cast<std::size_t>(xByte) * 8U;
    std::uint8_t packed = 0;
    for (int bit = 0; bit < 8; ++bit) {
        const auto pixel = static_cast<std::uint8_t>(indexed[start + static_cast<std::size_t>(bit)]);
        if (pixel != 0 && pixel != 15)
            throw std::invalid_argument("VRM_IMAGE_CHK requires one-plane black/white indexed raster");
        if (pixel == 15) packed |= static_cast<std::uint8_t>(0x80U >> bit);
    }
    return packed;
}

inline int endingVramImageScore(std::string_view indexed, int width,
                               int startXByte, int startY) {
    // Source MUL 60 and subsequent LODSB/LODSB + 58-byte step on every row.
    if (width != 480 || startXByte < 0 || startXByte + 1 >= 60 || startY < 0 ||
        static_cast<std::size_t>(startY + 16) * 480U > indexed.size()) {
        throw std::out_of_range("VRM_IMAGE_CHK 16x2-byte source exceeds ARA005");
    }
    int score = 0;
    for (int row = 0; row < 16; ++row) {
        const auto first = endingPackedMonoByte(indexed, width, startXByte, startY + row);
        const auto second = endingPackedMonoByte(indexed, width, startXByte + 1, startY + row);
        // The source awards 3 for 00h in EACH byte, 1 for a mixed
        // byte, and 0 for FFh. In the second-byte 00h branch, two
        // INC BX instructions change ZF before the subsequent JE:
        // for BX in this bounded range the extra INC always executes.
        if (first != 0xffU) score += first == 0 ? 3 : 1;
        if (second != 0xffU) score += second == 0 ? 3 : 1;
    }
    return score;
}

// VRMPRINT_LIN bucket thresholds (BX=0 / <=3 / <=5 / >5).
inline int endingVramImageWaitTicks(int score) {
    if (score < 0 || score > 96) throw std::out_of_range("VRM_IMAGE_CHK invalid score");
    return score == 0 ? 0 : score <= 3 ? 60 : score <= 5 ? 20 : 6;
}

} // namespace pm2
