#pragma once

#include "pm2/native_api.hpp"

#include <array>
#include <cstdint>
#include <optional>

namespace pm2 {

enum class Pc98ChildModule : std::uint8_t {
    None,
    NameIn,
    Ending,
    DiskTool,
};

struct Pc98ChildIdentity {
    Pc98ChildModule module{Pc98ChildModule::None};
    std::uint64_t generation{};
    std::uint16_t debugSnapshot{};
};

class Pc98ChildRuntime {
public:
    void activate(Pc98ChildModule module, std::uint16_t childDemo);
    void reset() noexcept;
    [[nodiscard]] Pc98ChildIdentity beginCall(bool retryingPendingCall);
    void finishCall(bool remainsPending) noexcept;
    void restore(Pc98ChildIdentity identity,
                 std::optional<Pc98ChildIdentity> pendingCall = std::nullopt);
    [[nodiscard]] Pc98ChildIdentity identity() const noexcept;
    [[nodiscard]] std::optional<Pc98ChildIdentity> pendingCallIdentity() const noexcept;

private:
    Pc98ChildIdentity identity_{};
    std::optional<Pc98ChildIdentity> pendingCallIdentity_;
};

struct Pc98ChildCallFrame {
    std::uint16_t function{};
    std::uint16_t subfunction{};
    std::array<std::uint16_t, 6> parameters{};
    std::uint16_t exitStatus{};
};

Pc98ChildCallFrame decodePc98ChildRun(
    const PmBasicAbiState& parent,
    const std::array<std::uint16_t, 6>& previousParameters,
    std::uint16_t previousExitStatus);

void applyPc98ChildRunResult(
    std::uint16_t exitStatus, PmBasicAbiState& parent);

} // namespace pm2
