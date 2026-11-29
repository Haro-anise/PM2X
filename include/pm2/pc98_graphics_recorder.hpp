#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <mutex>
#include <string>
#include <vector>

namespace pm2 {

struct Pc98GraphicsCommandDraft {
    std::string operation;
    std::string sourceScript;
    std::size_t sourceLine{};
    std::size_t sourceColumn{};
    std::array<std::int32_t, 8> inputRegisters{};
    std::array<std::int32_t, 8> resultRegisters{};
    std::vector<std::string> resolvedStringArguments;
    std::vector<std::string> argumentExpressions;
    bool nativeResolved{true};
    bool yielded{};
    bool repeatOnYield{};
    std::string yieldReason;
    // 0=the session's visible PT surface, 1=its virtual PT surface, -1=not
    // resolved by the current adapter. These are logical surface IDs, not GDC
    // hardware page numbers.
    std::int32_t logicalPage{-1};
    std::int32_t bank{-1};
    std::uint64_t bankGeneration{};
};

struct Pc98GraphicsCommand {
    std::uint64_t epoch{};
    std::uint64_t sequence{};
    std::string operation;
    std::string sourceScript;
    std::size_t sourceLine{};
    std::size_t sourceColumn{};
    std::array<std::int32_t, 8> inputRegisters{};
    std::array<std::int32_t, 8> resultRegisters{};
    std::vector<std::string> resolvedStringArguments;
    std::vector<std::string> argumentExpressions;
    bool nativeResolved{true};
    bool yielded{};
    bool repeatOnYield{};
    std::string yieldReason;
    std::int32_t logicalPage{-1};
    std::int32_t bank{-1};
    std::uint64_t bankGeneration{};
    std::uint64_t waitFence{};
    std::uint64_t presentFence{};
    bool payloadTruncated{};
};

struct Pc98GraphicsReplayBatch {
    std::uint64_t epoch{};
    std::uint64_t throughSequence{};
    bool historyGap{};
    std::vector<Pc98GraphicsCommand> commands;
};

// Bounded, metadata-only shadow trace. It never stores pixels, invokes a
// native, or presents a frame. The frontend explicitly advances presentFence
// after its existing presentation path completes.
class Pc98GraphicsCommandRecorder {
public:
    explicit Pc98GraphicsCommandRecorder(std::size_t capacity = 1024U);

    std::uint64_t beginEpoch();
    std::uint64_t record(Pc98GraphicsCommandDraft draft);
    void noteWaitFence();
    std::uint64_t notePresentFence();

    // Claims each retained command once. If bounded history evicted an
    // unconsumed command, report a gap and require explicit resynchronization.
    Pc98GraphicsReplayBatch consumePending(std::size_t maximum = 1024U);
    void resynchronizeToNewest();

    std::vector<Pc98GraphicsCommand> commands() const;
    std::size_t size() const;
    std::size_t capacity() const noexcept { return capacity_; }
    std::uint64_t epoch() const;
    std::uint64_t replayCursor() const;
    std::uint64_t waitFence() const;
    std::uint64_t presentFence() const;
    std::uint64_t droppedCommandCount() const;

private:
    const std::size_t capacity_;
    mutable std::mutex mutex_;
    std::deque<Pc98GraphicsCommand> commands_;
    std::uint64_t epoch_{};
    std::uint64_t nextSequence_{1};
    std::uint64_t replayCursor_{};
    std::uint64_t waitFence_{};
    std::uint64_t presentFence_{};
    std::uint64_t droppedCommandCount_{};
};

} // namespace pm2
