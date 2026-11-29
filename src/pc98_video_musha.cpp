#include "pm2/pc98_video_musha.hpp"

#include "pm2/error.hpp"
#include "pm2/pc98_layout.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>

namespace pm2 {
namespace {

constexpr int kFrameWidth = 640;
constexpr int kFrameHeight = 480;
constexpr int kPageHeight = 400;
constexpr int kChipSize = 16;
constexpr std::size_t kPagePixels =
    static_cast<std::size_t>(kFrameWidth) * kPageHeight;
constexpr std::size_t kFramePixels =
    static_cast<std::size_t>(kFrameWidth) * kFrameHeight;

std::size_t spriteFrameStart(MushaDirection direction,
                             std::uint8_t animationPhase) noexcept {
    constexpr std::array<std::array<std::size_t, 2>, 4> kFrames{{
        {{0, 2}}, {{4, 6}}, {{8, 10}}, {{12, 14}},
    }};
    const auto index = static_cast<std::size_t>(direction);
    if (index >= kFrames.size()) return 0U;
    return kFrames[index][animationPhase & 1U];
}

} // namespace

bool Pc98VideoMusha::rasterizeIndexedFrame(
    const MushaPresentationState& state,
    std::vector<std::uint8_t>& indices,
    std::string& error) {
    indices.clear();
    error.clear();
    if (!state.active || state.resources == nullptr) {
        error = "Musha source raster requested without active field";
        return false;
    }
    const auto& resources = *state.resources;
    const auto expectedCells =
        static_cast<std::size_t>(resources.descriptor.width) *
        static_cast<std::size_t>(resources.descriptor.height);
    if (resources.map_words.size() != expectedCells ||
        resources.attributes.size() != expectedCells) {
        error = "Musha source MAP/ATR dimensions are invalid";
        return false;
    }

    std::array<MushaDecodedBank, 7> decoded{};
    std::array<bool, 7> present{};
    try {
        for (std::size_t bank = 0; bank < resources.banks.size(); ++bank) {
            if ((resources.loaded_bank_mask &
                 static_cast<std::uint8_t>(1U << bank)) == 0U) {
                continue;
            }
            decoded[bank] = decode_musha_bnk(resources.banks[bank]);
            present[bank] = true;
        }
    } catch (const Error& ex) {
        error = ex.what();
        return false;
    }

    indices.assign(kFramePixels, 0U);
    const auto put = [&](int x, int y, std::uint8_t index) {
        if (x < 0 || y < 0 || x >= kFrameWidth || y >= kFrameHeight) return;
        indices[static_cast<std::size_t>(y) * kFrameWidth +
                static_cast<std::size_t>(x)] = index & 0x0fU;
    };
    const auto applyForegroundMask = [&](std::uint16_t mapWord,
                                         int tileX, int tileY) {
        const auto maskIndex = static_cast<std::size_t>(
            (mapWord & 0xfc00U) >> 10U);
        if (maskIndex == 0U) return;
        if (!present[4])
            throw Error("Musha MAP foreground mask requires bank 4");
        const auto& foreground = decoded[4].chips[maskIndex];
        const auto& mask = decoded[4].chips[maskIndex + 64U];
        for (int y = 0; y < kChipSize; ++y) {
            for (int x = 0; x < kChipSize; ++x) {
                const int screenX = tileX + x;
                const int screenY = tileY + y;
                if (screenX < 0 || screenY < 0 ||
                    screenX >= kFrameWidth || screenY >= kFrameHeight)
                    continue;
                const auto chipPixel = static_cast<std::size_t>(y) * 16U +
                                       static_cast<std::size_t>(x);
                const auto pixel = static_cast<std::size_t>(screenY) *
                                       kFrameWidth +
                                   static_cast<std::size_t>(screenX);
                indices[pixel] = static_cast<std::uint8_t>(
                    (indices[pixel] & mask.pixels[chipPixel]) |
                    foreground.pixels[chipPixel]);
            }
        }
    };

    try {
        for (int tileY = 0; tileY < Pc98MushaLayout::viewSizeTilesY; ++tileY) {
            const int mapY = state.map_y + tileY;
            if (mapY < 0 || mapY >= resources.descriptor.height) continue;
            for (int tileX = 0;
                 tileX < Pc98MushaLayout::columnsOnViewRow(tileY); ++tileX) {
                const int mapX = state.map_x + tileX;
                if (mapX < 0 || mapX >= resources.descriptor.width) continue;
                const auto mapIndex = static_cast<std::size_t>(mapY) *
                                          static_cast<std::size_t>(
                                              resources.descriptor.width) +
                                      static_cast<std::size_t>(mapX);
                const auto originalWord = resources.map_words[mapIndex];
                const auto mapWord = state.alternate_background
                    ? musha_animated_map_word(state.map, originalWord) : originalWord;
                const auto address = resolve_musha_chip(
                    mapWord, resources.loaded_bank_mask);
                if (!present[address.bank])
                    throw Error("Musha field chip references missing decoded bank");
                const auto& chip = decoded[address.bank].chips[address.chip];
                const auto anchor = Pc98MushaLayout::screenTileAnchor(
                    tileX, tileY);
                for (int y = 0; y < kChipSize; ++y)
                    for (int x = 0; x < kChipSize; ++x)
                        put(anchor.x + x, anchor.y + y,
                            chip.pixels[static_cast<std::size_t>(y) * 16U +
                                        static_cast<std::size_t>(x)]);
                applyForegroundMask(mapWord, anchor.x, anchor.y);
            }
        }

        if (present[5] && state.girl_visible) {
            const auto firstChip = spriteFrameStart(
                state.direction, state.girl_animation_phase);
            const auto playerAnchor = Pc98MushaLayout::screenTileAnchor(
                state.girl_x, state.girl_y);
            for (int row = 0; row < 3; ++row) {
                for (int column = 0; column < 2; ++column) {
                    const auto cellOrder =
                        musha_girl_cell_order(state, column, row);
                    if (cellOrder == MushaGirlCellOrder::Hidden) continue;
                    const auto chipNumber = firstChip +
                        static_cast<std::size_t>(row * 16 + column);
                    const auto& chip = decoded[5].chips[chipNumber];
                    const auto& mask = decoded[5].chips[chipNumber + 48U];
                    const int originX = playerAnchor.x + column * kChipSize;
                    const int originY = playerAnchor.y + row * kChipSize;
                    for (int y = 0; y < kChipSize; ++y) {
                        for (int x = 0; x < kChipSize; ++x) {
                            const int screenX = originX + x;
                            const int screenY = originY + y;
                            if (screenX < 0 || screenY < 0 ||
                                screenX >= kFrameWidth || screenY >= kFrameHeight)
                                continue;
                            const auto pixel = static_cast<std::size_t>(screenY) *
                                                   kFrameWidth +
                                               static_cast<std::size_t>(screenX);
                            const auto chipPixel = static_cast<std::size_t>(y) *
                                                       16U +
                                                   static_cast<std::size_t>(x);
                            indices[pixel] = static_cast<std::uint8_t>(
                                (indices[pixel] & mask.pixels[chipPixel]) |
                                chip.pixels[chipPixel]);
                        }
                    }
                    if (cellOrder ==
                        MushaGirlCellOrder::ForegroundMaskOverCharacter) {
                        const int mapX = state.map_x + state.girl_x + column;
                        const int mapY = state.map_y + state.girl_y + row;
                        if (mapX >= 0 && mapX < resources.descriptor.width &&
                            mapY >= 0 && mapY < resources.descriptor.height) {
                            const auto mapIndex = static_cast<std::size_t>(mapY) *
                                                      static_cast<std::size_t>(
                                                          resources.descriptor.width) +
                                                  static_cast<std::size_t>(mapX);
                            applyForegroundMask(resources.map_words[mapIndex],
                                                originX, originY);
                        }
                    }
                }
            }
        }
    } catch (const Error& ex) {
        error = ex.what();
        indices.clear();
        return false;
    }
    return true;
}

bool Pc98VideoMusha::rasterizeViewport(
    RetailBackgroundState& target, const MushaPresentationState& state,
    std::string_view sourceScript, std::size_t sourceLine,
    std::string& error) {
    error.clear();
    if (target.width != kFrameWidth || target.height != kPageHeight ||
        target.indexedPixels.size() != kPagePixels ||
        target.alpha.size() != kPagePixels) {
        error = "Musha source target must be a complete 640x400 video page";
        return false;
    }
    std::vector<std::uint8_t> frame;
    if (!rasterizeIndexedFrame(state, frame, error)) return false;

    const auto& resources = *state.resources;
    for (int tileY = 0; tileY < Pc98MushaLayout::viewSizeTilesY; ++tileY) {
        const int mapY = state.map_y + tileY;
        if (mapY < 0 || mapY >= resources.descriptor.height) continue;
        const int columns = Pc98MushaLayout::columnsOnViewRow(tileY);
        for (int tileX = 0; tileX < columns; ++tileX) {
            const int mapX = state.map_x + tileX;
            if (mapX < 0 || mapX >= resources.descriptor.width) continue;
            const auto anchor = Pc98MushaLayout::screenTileAnchor(tileX, tileY);
            for (int y = 0; y < kChipSize; ++y) {
                const int screenY = anchor.y + y;
                if (screenY < 0 || screenY >= target.height) continue;
                for (int x = 0; x < kChipSize; ++x) {
                    const int screenX = anchor.x + x;
                    if (screenX < 0 || screenX >= target.width) continue;
                    const auto source = static_cast<std::size_t>(screenY) *
                                            kFrameWidth +
                                        static_cast<std::size_t>(screenX);
                    const auto destination = static_cast<std::size_t>(screenY) *
                                                 static_cast<std::size_t>(
                                                     target.width) +
                                             static_cast<std::size_t>(screenX);
                    target.indexedPixels[destination] = frame[source];
                    target.alpha[destination] = 255U;
                }
            }
        }
    }
    target.active = true;
    target.resource = "KOSO7/VIEWMAP";
    target.sourceScript = sourceScript;
    target.sourceLine = sourceLine;
    return true;
}

} // namespace pm2
