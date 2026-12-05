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

void Pc98TickScheduler::clearWaitTimers() noexcept {
    // V98TMVCLR leaves VSYNC5, VSYNC8, VSYNCJ, VSYNCR intact.
    for (const auto index : {0U, 1U, 2U, 3U, 5U, 6U}) counters_[index] = 0;
}

void Pc98TickScheduler::saveValues() noexcept {
    // V98TMVSAV: C,2,3,4,5,6,7,R,J. Deliberately excludes 8.
    std::copy_n(counters_.begin(), savedCounters_.size(), savedCounters_.begin());
    savedRunCounter_ = runCounter_;
    savedJumpCounter_ = jumpCounter_;
}

void Pc98TickScheduler::loadValues() noexcept {
    std::copy(savedCounters_.begin(), savedCounters_.end(), counters_.begin());
    runCounter_ = savedRunCounter_;
    jumpCounter_ = savedJumpCounter_;
}

const std::vector<Pc98TickEvent>& Pc98TickScheduler::advance(bool vsyncJump) {
    events_.clear();
    if (!running_) return events_;
    for (auto& value : counters_) if (value > 0) --value;
    if (jumpCounter_ > 0) --jumpCounter_;
    events_.push_back(Pc98TickEvent::Counters);
    ++tick_;
    ++runCounter_; // WORD overflow, independent of host time
    events_.push_back(Pc98TickEvent::TickIncrement);
    // TMINT_SET_JUMP checks J == 1 *after* decrement.
    if (vsyncJump || jumpCounter_ == 1) {
        events_.push_back(Pc98TickEvent::Jump);
        return events_;
    }
    events_.push_back(Pc98TickEvent::Pmdvrt);
    if ((keys_[4] & 0x40U) != 0) {
        clearWaitTimers();
        events_.push_back(Pc98TickEvent::F3Clear);
    }
    events_.push_back(Pc98TickEvent::KeyMusic);
    if (paletteInterrupt_) events_.push_back(Pc98TickEvent::PaletteEffects);
    events_.push_back(Pc98TickEvent::Intmus);
    return events_;
}

} // namespace pm2
