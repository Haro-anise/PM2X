#include "pm2/pc98_graphics_recorder.hpp"

#include <algorithm>
#include <cctype>
#include <limits>
#include <utility>

namespace pm2 {
namespace {

constexpr std::size_t kMaxOperationBytes = 64U;
constexpr std::size_t kMaxSourceBytes = 256U;
constexpr std::size_t kMaxYieldReasonBytes = 256U;
constexpr std::size_t kMaxArgumentCount = 16U;
constexpr std::size_t kMaxArgumentBytes = 16U * 1024U;

void clampString(std::string& value, std::size_t maximum, bool& truncated) {
    if (value.size() <= maximum) return;
    value.resize(maximum);
    truncated = true;
}

void clampArguments(std::vector<std::string>& values, bool& truncated) {
    if (values.size() > kMaxArgumentCount) {
        values.resize(kMaxArgumentCount);
        truncated = true;
    }
    std::size_t remaining = kMaxArgumentBytes;
    for (auto& value : values) {
        if (value.size() > remaining) {
            value.resize(remaining);
            remaining = 0;
            truncated = true;
        } else {
            remaining -= value.size();
        }
    }
}

void normalizeOperation(std::string& value) {
    std::transform(value.begin(), value.end(), value.begin(),
                   [](unsigned char byte) {
                       return static_cast<char>(std::toupper(byte));
                   });
}

std::uint64_t incrementSaturated(std::uint64_t value) noexcept {
    return value == std::numeric_limits<std::uint64_t>::max() ? value : value + 1U;
}

} // namespace

Pc98GraphicsCommandRecorder::Pc98GraphicsCommandRecorder(std::size_t capacity)
    : capacity_(std::max<std::size_t>(1U, capacity)) {}

std::uint64_t Pc98GraphicsCommandRecorder::beginEpoch() {
    std::scoped_lock lock(mutex_);
    epoch_ = epoch_ == std::numeric_limits<std::uint64_t>::max() ? 1U
                                                                 : epoch_ + 1U;
    commands_.clear();
    nextSequence_ = 1;
    replayCursor_ = 0;
    waitFence_ = 0;
    presentFence_ = 0;
    droppedCommandCount_ = 0;
    return epoch_;
}

std::uint64_t Pc98GraphicsCommandRecorder::record(
    Pc98GraphicsCommandDraft draft) {
    std::scoped_lock lock(mutex_);
    if (nextSequence_ == std::numeric_limits<std::uint64_t>::max()) {
        epoch_ = epoch_ == std::numeric_limits<std::uint64_t>::max() ? 1U
                                                                     : epoch_ + 1U;
        commands_.clear();
        nextSequence_ = 1;
        replayCursor_ = 0;
        waitFence_ = 0;
        presentFence_ = 0;
        droppedCommandCount_ = 0;
    }

    Pc98GraphicsCommand command;
    command.epoch = epoch_;
    command.sequence = nextSequence_++;
    command.operation = std::move(draft.operation);
    normalizeOperation(command.operation);
    command.sourceScript = std::move(draft.sourceScript);
    command.sourceLine = draft.sourceLine;
    command.sourceColumn = draft.sourceColumn;
    command.inputRegisters = draft.inputRegisters;
    command.resultRegisters = draft.resultRegisters;
    command.resolvedStringArguments = std::move(draft.resolvedStringArguments);
    command.argumentExpressions = std::move(draft.argumentExpressions);
    command.nativeResolved = draft.nativeResolved;
    command.yielded = draft.yielded;
    command.repeatOnYield = draft.repeatOnYield;
    command.yieldReason = std::move(draft.yieldReason);
    command.logicalPage = draft.logicalPage;
    command.bank = draft.bank;
    command.bankGeneration = draft.bankGeneration;
    command.waitFence = waitFence_;
    command.presentFence = presentFence_;
    clampString(command.operation, kMaxOperationBytes, command.payloadTruncated);
    clampString(command.sourceScript, kMaxSourceBytes, command.payloadTruncated);
    clampString(command.yieldReason, kMaxYieldReasonBytes,
                command.payloadTruncated);
    clampArguments(command.resolvedStringArguments, command.payloadTruncated);
    clampArguments(command.argumentExpressions, command.payloadTruncated);

    if (commands_.size() == capacity_) {
        commands_.pop_front();
        droppedCommandCount_ = incrementSaturated(droppedCommandCount_);
    }
    commands_.push_back(std::move(command));
    return commands_.back().sequence;
}

void Pc98GraphicsCommandRecorder::noteWaitFence() {
    std::scoped_lock lock(mutex_);
    waitFence_ = incrementSaturated(waitFence_);
}

std::uint64_t Pc98GraphicsCommandRecorder::notePresentFence() {
    std::scoped_lock lock(mutex_);
    presentFence_ = incrementSaturated(presentFence_);
    return presentFence_;
}

Pc98GraphicsReplayBatch Pc98GraphicsCommandRecorder::consumePending(
    std::size_t maximum) {
    std::scoped_lock lock(mutex_);
    Pc98GraphicsReplayBatch batch;
    batch.epoch = epoch_;
    batch.throughSequence = replayCursor_;
    if (commands_.empty() || maximum == 0U) return batch;
    if (replayCursor_ < commands_.front().sequence - 1U) {
        batch.historyGap = true;
        return batch;
    }
    for (const auto& command : commands_) {
        if (command.sequence <= replayCursor_) continue;
        if (batch.commands.size() == maximum) break;
        batch.commands.push_back(command);
        replayCursor_ = command.sequence;
    }
    batch.throughSequence = replayCursor_;
    return batch;
}

void Pc98GraphicsCommandRecorder::resynchronizeToNewest() {
    std::scoped_lock lock(mutex_);
    replayCursor_ = nextSequence_ - 1U;
}

std::vector<Pc98GraphicsCommand> Pc98GraphicsCommandRecorder::commands() const {
    std::scoped_lock lock(mutex_);
    return {commands_.begin(), commands_.end()};
}

std::size_t Pc98GraphicsCommandRecorder::size() const {
    std::scoped_lock lock(mutex_);
    return commands_.size();
}

std::uint64_t Pc98GraphicsCommandRecorder::epoch() const {
    std::scoped_lock lock(mutex_);
    return epoch_;
}

std::uint64_t Pc98GraphicsCommandRecorder::replayCursor() const {
    std::scoped_lock lock(mutex_);
    return replayCursor_;
}

std::uint64_t Pc98GraphicsCommandRecorder::waitFence() const {
    std::scoped_lock lock(mutex_);
    return waitFence_;
}

std::uint64_t Pc98GraphicsCommandRecorder::presentFence() const {
    std::scoped_lock lock(mutex_);
    return presentFence_;
}

std::uint64_t Pc98GraphicsCommandRecorder::droppedCommandCount() const {
    std::scoped_lock lock(mutex_);
    return droppedCommandCount_;
}

} // namespace pm2
