#pragma once

#include <array>
#include <cstdint>
#include <vector>

namespace pm2 {

enum class Pc98TickEvent : std::uint8_t {
    Counters, TickIncrement, Pmdvrt, KeyMusic, PaletteEffects, Intmus
};

// Deterministic source-contract model. A host frame must call advance() only
// when the emulated PC-98 ticker advances; presentation FPS is not a clock.
class Pc98TickScheduler {
public:
    void setCounter(std::size_t index, std::uint16_t ticks);
    std::uint16_t counter(std::size_t index) const;
    std::uint64_t tick() const noexcept { return tick_; }
    void setKeyTable(const std::array<std::uint8_t, 16>& keys) noexcept;
    bool keyTrigger() const noexcept;
    bool keyOffPoll() noexcept;
    bool keyAnyPoll() noexcept;
    const std::vector<Pc98TickEvent>& advance(bool vsyncJump = false);
    const std::array<std::uint8_t, 16>& keyTable() const noexcept { return keys_; }

private:
    std::array<std::uint16_t, 8> counters_{};
    std::array<std::uint8_t, 16> keys_{};
    std::uint64_t tick_{};
    std::uint8_t releasePolls_{};
    bool keyAnyArmed_{};
    std::vector<Pc98TickEvent> events_;
};

} // namespace pm2
