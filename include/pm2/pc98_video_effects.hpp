#pragma once

#include "pm2/pc98_palette.hpp"

#include <cstdint>
#include <array>
#include <cstddef>
#include <optional>
#include <string>
#include <string_view>

namespace pm2 {

// Ordinals are the source jump-table positions in KOSO/BBCTOOL3.ASM.
enum class Pc98EfcSelector : std::uint8_t {
    FadeIn = 0,
    FadeOut = 1,
    WhiteFlash = 2,
    WhiteIn = 3,
    WhiteOut = 4,
    ColorFlash = 5,
    ColorFull = 6,
    Black = 7,
    White = 8,
    BrightnessIn = 9,
    BrightnessOut = 10,
    ColorBack = 11,
    ColorReturn = 12,
    FastWhite = 13,
    PaletteOverlay = 14,
    PaletteMix = 15,
    NormalColor = 16,
    Down50Percent = 17,
    Palette10On = 18,
    Palette10Off = 19,
    InterruptFadeOut = 20,
    InterruptFadeIn = 21,
    InterruptWhiteIn = 22,
    InterruptWhiteOut = 23,
    Palette567On = 24,
    Palette567Off = 25,
};

std::optional<Pc98EfcSelector> pc98EfcSelectorFromValue(
    std::int32_t value) noexcept;
std::string_view pc98EfcSelectorRoutine(Pc98EfcSelector selector) noexcept;
bool pc98EfcSelectorUsesInterruptTimer(Pc98EfcSelector selector) noexcept;

struct Pc98VideoEffectsState {
    std::int32_t selector{-1};
    bool active{};
    std::uint8_t phase{};
    std::int32_t waitTicks{};
    std::uint64_t sourceTick{};
    std::uint64_t commandSerial{};
    Pc98HsbPalette originalPalette{};
    bool hasPaletteSnapshot{};
    std::string sourceScript;
    std::size_t sourceLine{};
    bool operator==(const Pc98VideoEffectsState&) const = default;
};

class Pc98VideoEffects {
public:
    const Pc98VideoEffectsState& state() const noexcept { return state_; }
    void startEfc(Pc98EfcSelector selector, std::string sourceScript = {},
                  std::size_t sourceLine = 0);
    void setOriginalPalette(const Pc98HsbPalette& palette) noexcept;
    void setWaitTicks(std::int32_t ticks);
    void advancePhase() noexcept;
    void finishEfc() noexcept;
    void advanceSourceTick() noexcept;
    void advanceSourceTick(bool advanceWait) noexcept;

private:
    Pc98VideoEffectsState state_{};
};

} // namespace pm2
