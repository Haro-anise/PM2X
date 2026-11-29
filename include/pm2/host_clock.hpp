#pragma once

#include <algorithm>
#include <chrono>
#include <cstdint>

namespace pm2 {

class HostClock {
public:
    using Clock = std::chrono::steady_clock;
    using TimePoint = Clock::time_point;

    enum class Cadence { Nominal60Hz, Pc98Default24kHz };

    explicit HostClock(TimePoint origin = Clock::now(),
                       Cadence cadence = Cadence::Nominal60Hz) noexcept
        : origin_(origin), lastObserved_(origin), pauseStarted_(origin),
          cadence_(cadence) {}

    [[nodiscard]] std::uint64_t tick60() noexcept {
        return tick60At(Clock::now());
    }

    [[nodiscard]] std::uint64_t tick60At(TimePoint now) noexcept {
        const auto effective = normalize(now);
        if (paused_) {
            return lastTick_;
        }
        const auto elapsed = effective - origin_ - pausedDuration_;
        if (elapsed <= Clock::duration::zero()) {
            return lastTick_;
        }
        const auto ns = std::chrono::duration_cast<std::chrono::nanoseconds>(elapsed).count();
        // NP2 GDC master SYNC, default 24 kHz profile. 2,631,575 Hz /
        // 106 horizontal units is truncated to 24,826 Hz, then / 440 lines.
        const bool pc98 = cadence_ == Cadence::Pc98Default24kHz;
        const std::uint64_t numerator = pc98 ? 24826U : 60U;
        const std::uint64_t denominator = pc98 ? 440000000000ULL : 1000000000ULL;
        const auto elapsedNs = static_cast<std::uint64_t>(ns);
        const auto ticks = (elapsedNs / denominator) * numerator +
                           (elapsedNs % denominator) * numerator / denominator;
        lastTick_ = std::max(lastTick_, ticks);
        return lastTick_;
    }

    void pause() noexcept { pauseAt(Clock::now()); }

    void pauseAt(TimePoint now) noexcept {
        if (paused_) return;
        pauseStarted_ = normalize(now);
        (void)tick60At(pauseStarted_);
        paused_ = true;
    }

    void resume() noexcept { resumeAt(Clock::now()); }

    void resumeAt(TimePoint now) noexcept {
        if (!paused_) return;
        const auto effective = normalize(now);
        if (effective > pauseStarted_) {
            pausedDuration_ += effective - pauseStarted_;
        }
        paused_ = false;
    }

    [[nodiscard]] bool paused() const noexcept { return paused_; }

private:
    TimePoint normalize(TimePoint now) noexcept {
        if (now < origin_) now = origin_;
        if (now < lastObserved_) now = lastObserved_;
        lastObserved_ = now;
        return now;
    }

    TimePoint origin_{};
    TimePoint lastObserved_{};
    TimePoint pauseStarted_{};
    Clock::duration pausedDuration_{};
    std::uint64_t lastTick_{};
    bool paused_{};
    Cadence cadence_{};
};

} // namespace pm2
