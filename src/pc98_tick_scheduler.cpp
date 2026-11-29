#include "pm2/pc98_tick_scheduler.hpp"

#include "pm2/error.hpp"

#include <algorithm>

namespace pm2 {

void Pc98TickScheduler::setCounter(std::size_t index, std::uint16_t ticks) {
    if (index >= counters_.size()) throw Error("PC-98 timer index is outside 0..7");
    counters_[index] = ticks;
}

std::uint16_t Pc98TickScheduler::counter(std::size_t index) const {
    if (index >= counters_.size()) throw Error("PC-98 timer index is outside 0..7");
    return counters_[index];
}

void Pc98TickScheduler::setKeyTable(
    const std::array<std::uint8_t, 16>& keys) noexcept {
    keys_ = keys;
}

bool Pc98TickScheduler::keyTrigger() const noexcept {
    return std::any_of(keys_.begin(), keys_.end(),
                       [](std::uint8_t key) { return (key & 0x3fU) != 0U; });
}

bool Pc98TickScheduler::keyOffPoll() noexcept {
    if (keyTrigger()) {
        releasePolls_ = 0;
        return false;
    }
    if (releasePolls_ < 5U) ++releasePolls_;
    return releasePolls_ >= 5U;
}

bool Pc98TickScheduler::keyAnyPoll() noexcept {
    if (!keyAnyArmed_) {
        if (keyOffPoll()) keyAnyArmed_ = true;
        return false;
    }
    return keyTrigger();
}

const std::vector<Pc98TickEvent>& Pc98TickScheduler::advance(bool vsyncJump) {
    events_.clear();
    for (auto& value : counters_) if (value > 0) --value;
    events_.push_back(Pc98TickEvent::Counters);
    ++tick_;
    events_.push_back(Pc98TickEvent::TickIncrement);
    if (vsyncJump) return events_;
    events_.push_back(Pc98TickEvent::Pmdvrt);
    events_.push_back(Pc98TickEvent::KeyMusic);
    events_.push_back(Pc98TickEvent::PaletteEffects);
    events_.push_back(Pc98TickEvent::Intmus);
    return events_;
}

} // namespace pm2
