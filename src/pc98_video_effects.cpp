#include "pm2/pc98_video_effects.hpp"

#include "pm2/error.hpp"

#include <array>
#include <limits>
#include <utility>

namespace pm2 {
namespace {

constexpr std::array<std::string_view, 26> kEfcRoutines{
    "FEDIN", "FEDOUT", "WHTFLS", "WHTIN", "WHTOUT", "COLFLS",
    "COLFUL", "BLACK", "WHITE", "BRIIN", "BRIOUT", "COLBCK",
    "COLRET", "FFWHT", "EFC_PLTOL", "PLTMIX", "NORMIN", "DWN50P",
    "PLTINT_P10_ON", "PLTINT_P10_OFF", "PLTINT_FO", "PLTINT_FI",
    "PLTINT_WI", "PLTINT_WO", "PLTINT_P567_ON", "PLTINT_P567_OFF"};

} // namespace

std::optional<Pc98EfcSelector> pc98EfcSelectorFromValue(
    std::int32_t value) noexcept {
    if (value < 0 || value >= static_cast<std::int32_t>(kEfcRoutines.size())) {
        return std::nullopt;
    }
    return static_cast<Pc98EfcSelector>(value);
}

std::string_view pc98EfcSelectorRoutine(Pc98EfcSelector selector) noexcept {
    const auto index = static_cast<std::size_t>(selector);
    if (index >= kEfcRoutines.size()) return {};
    return kEfcRoutines[index];
}

bool pc98EfcSelectorUsesInterruptTimer(Pc98EfcSelector selector) noexcept {
    const auto index = static_cast<std::size_t>(selector);
    return index >= 18U && index <= 25U;
}

void Pc98VideoEffects::startEfc(Pc98EfcSelector selector,
                                std::string sourceScript,
                                std::size_t sourceLine) {
    if (pc98EfcSelectorRoutine(selector).empty()) {
        throw Error("EFC selector is outside source dispatch 0..25");
    }
    state_.selector = static_cast<std::int32_t>(selector);
    state_.active = true;
    state_.phase = 0;
    state_.waitTicks = 0;
    ++state_.commandSerial;
    state_.originalPalette = {};
    state_.hasPaletteSnapshot = false;
    state_.sourceScript = std::move(sourceScript);
    state_.sourceLine = sourceLine;
}

void Pc98VideoEffects::setOriginalPalette(
    const Pc98HsbPalette& palette) noexcept {
    state_.originalPalette = palette;
    state_.hasPaletteSnapshot = true;
}

void Pc98VideoEffects::setWaitTicks(std::int32_t ticks) {
    if (ticks < 0 || !state_.active) {
        throw Error("PC-98 video effect wait is invalid");
    }
    state_.waitTicks = ticks;
}

void Pc98VideoEffects::advancePhase() noexcept {
    if (state_.phase < std::numeric_limits<std::uint8_t>::max()) ++state_.phase;
}

void Pc98VideoEffects::finishEfc() noexcept {
    state_.active = false;
    state_.phase = 0;
    state_.waitTicks = 0;
}

void Pc98VideoEffects::advanceSourceTick() noexcept {
    advanceSourceTick(true);
}

void Pc98VideoEffects::advanceSourceTick(bool advanceWait) noexcept {
    ++state_.sourceTick;
    if (advanceWait && state_.active && state_.waitTicks > 0)
        --state_.waitTicks;
}

} // namespace pm2
