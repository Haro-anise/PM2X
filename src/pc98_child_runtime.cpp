#include "pm2/pc98_child_runtime.hpp"

#include <cstdint>
#include <limits>
#include <stdexcept>

namespace pm2 {
namespace {

std::uint16_t rawWord(std::int32_t value) noexcept {
    return static_cast<std::uint16_t>(static_cast<std::uint32_t>(value));
}

std::int32_t signedWord(std::uint16_t value) noexcept {
    if ((value & 0x8000U) == 0U) {
        return static_cast<std::int32_t>(value);
    }
    return static_cast<std::int32_t>(value) - 0x10000;
}

} // namespace

void Pc98ChildRuntime::activate(Pc98ChildModule module,
                                std::uint16_t childDemo) {
    if (module == Pc98ChildModule::None) {
        throw std::invalid_argument("cannot activate an empty PC-98 child image");
    }
    if (identity_.generation == std::numeric_limits<std::uint64_t>::max()) {
        throw std::overflow_error("PC-98 child image generation exhausted");
    }
    identity_.module = module;
    ++identity_.generation;
    identity_.debugSnapshot = childDemo;
}

void Pc98ChildRuntime::reset() noexcept {
    identity_ = {};
    pendingCallIdentity_.reset();
}

Pc98ChildIdentity Pc98ChildRuntime::beginCall(bool retryingPendingCall) {
    if (retryingPendingCall && pendingCallIdentity_) {
        return *pendingCallIdentity_;
    }
    pendingCallIdentity_ = identity_;
    return identity_;
}

void Pc98ChildRuntime::finishCall(bool remainsPending) noexcept {
    if (!remainsPending) pendingCallIdentity_.reset();
}

void Pc98ChildRuntime::restore(
    Pc98ChildIdentity identity,
    std::optional<Pc98ChildIdentity> pendingCall) {
    const auto valid = [](const Pc98ChildIdentity& value) {
        return static_cast<std::uint8_t>(value.module) <=
                   static_cast<std::uint8_t>(Pc98ChildModule::DiskTool) &&
               !(value.module == Pc98ChildModule::None &&
                 (value.debugSnapshot != 0U || value.generation != 0U)) &&
               !(value.module != Pc98ChildModule::None &&
                 value.generation == 0U);
    };
    if (!valid(identity) || (pendingCall && !valid(*pendingCall))) {
        throw std::invalid_argument("invalid PC-98 child identity");
    }
    identity_ = identity;
    pendingCallIdentity_ = pendingCall;
}

Pc98ChildIdentity Pc98ChildRuntime::identity() const noexcept {
    return identity_;
}

std::optional<Pc98ChildIdentity>
Pc98ChildRuntime::pendingCallIdentity() const noexcept {
    return pendingCallIdentity_;
}

Pc98ChildCallFrame decodePc98ChildRun(
    const PmBasicAbiState& parent,
    const std::array<std::uint16_t, 6>& previousParameters,
    std::uint16_t previousExitStatus) {
    Pc98ChildCallFrame frame;
    frame.function = rawWord(parent.bx);
    frame.subfunction = rawWord(parent.cx);
    frame.parameters = previousParameters;
    frame.parameters[0] = rawWord(parent.dx);
    frame.parameters[1] = rawWord(parent.si);
    frame.parameters[2] = rawWord(parent.di);
    frame.parameters[3] = rawWord(parent.bp);
    frame.parameters[4] = rawWord(parent.es);
    frame.exitStatus = previousExitStatus;
    return frame;
}

void applyPc98ChildRunResult(
    std::uint16_t exitStatus, PmBasicAbiState& parent) {
    parent.bx = signedWord(exitStatus);
}

} // namespace pm2
