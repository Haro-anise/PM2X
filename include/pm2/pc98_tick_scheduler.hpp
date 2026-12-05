#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace pm2 {

enum class Pc98TickEvent : std::uint8_t {
    Counters, TickIncrement, Jump, Pmdvrt, F3Clear, KeyMusic, PaletteEffects, Intmus
};

// Deterministic source-contract model. A host frame must call advance() only
// when the emulated PC-98 ticker advances; presentation FPS is not a clock.
class Pc98TickScheduler {
public:
    // 0..7 = VSYNCC, VSYNC2..8. VSYNCR and VSYNCJ are separate WORDs.
    // TMVSRT/TMVCNT install the IRQ without clearing resident words.
    void start() noexcept { running_ = true; }
    void end() noexcept { running_ = false; }
    void stop() noexcept { running_ = false; }
    void resume() noexcept { running_ = true; }
    bool running() const noexcept { return running_; }
    void clearWaitTimers() noexcept;
    void saveValues() noexcept;
    void loadValues() noexcept;
    std::uint16_t runCounter() const noexcept { return runCounter_; }
    std::uint16_t jumpCounter() const noexcept { return jumpCounter_; }
    void setJumpCounter(std::uint16_t value) noexcept { jumpCounter_ = value; }
    // First externally supplied timestamp is an origin, not replay of IRQ side effects.
    void establishOrigin(std::uint64_t elapsed) noexcept {
        if (running_) { tick_ += elapsed; runCounter_ = static_cast<std::uint16_t>(runCounter_ + elapsed); }
    }
    void setPaletteInterrupt(bool enabled) noexcept { paletteInterrupt_ = enabled; }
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
    std::uint64_t tick_{}; // monotonic host coordination, never restored by TMVLOD
    std::uint16_t runCounter_{};
    std::uint16_t jumpCounter_{};
    std::array<std::uint16_t, 7> savedCounters_{};
    std::uint16_t savedRunCounter_{};
    std::uint16_t savedJumpCounter_{};
    bool running_{true};
    bool paletteInterrupt_{};
    std::uint8_t releasePolls_{};
    bool keyAnyArmed_{};
    std::vector<Pc98TickEvent> events_;
};

} // namespace pm2
