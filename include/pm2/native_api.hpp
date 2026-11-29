#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace pm2 {

enum class PmBasicAbiCallOrigin {
    Source,
    HostGenerated,
};

struct PmBasicAbiState {
    PmBasicAbiCallOrigin callOrigin{PmBasicAbiCallOrigin::HostGenerated};
    std::int32_t ax{};
    std::int32_t bx{};
    std::int32_t cx{};
    std::int32_t dx{};
    std::int32_t si{};
    std::int32_t di{};
    std::int32_t bp{};
    std::int32_t es{};
    std::vector<std::string> stringArguments;
    // Keep the original argument spelling alongside the decoded values.  A
    // handful of PC-98 natives receive a numeric pointer expression (for
    // example C1=FFLNAME+AX) rather than a C++ string object.  The host can
    // therefore implement the ABI without guessing which register carried
    // the source expression.
    std::vector<std::string> argumentExpressions;

    // Host metadata for presentation/debug sinks.  The original ABI did not
    // pass source coordinates, but retaining them here lets a native text
    // implementation prove that displayed bytes came from KOSOTEXT rather
    // than from a hard-coded host string.
    std::string sourceScript;
    std::size_t sourceLine{};
    std::size_t sourceColumn{};

    // Native calls in the original executable often communicate through
    // named PM-BASIC variables (for example ISLCT and VAL_MONTH), not only
    // through CPU registers.  These hooks keep that ABI explicit without
    // coupling NativeApi itself to a particular VM implementation.
    std::function<std::int32_t(const std::string&)> readVariable;
    std::function<void(std::string, std::int32_t)> writeVariable;
    std::function<std::string(const std::string&)> readStringVariable;
    std::function<void(std::string, std::string)> writeStringVariable;
    std::function<std::string(std::uint16_t)> readGuestString;
    // Raw 8086 DS byte access for ASM translations that observe aliasing.
    std::function<std::uint8_t(std::uint16_t)> readGuestByte;
    std::function<void(std::uint16_t, std::uint8_t)> writeGuestByte;
    // Synchronizes host string mirrors after raw writes; does not alter RAM.
    std::function<void(std::uint16_t)> refreshGuestStringMirror;
    std::function<void(std::uint16_t, std::string)> writeGuestString;
    // PM-BASIC string registers are far pointers into fixed string buffers,
    // not C++ string values.  Native helpers such as VALSTR return a pointer
    // in SI, and STRCOPY receives pointer expressions such as C1+4.  Keep the
    // pointer operation explicit at the VM/host ABI boundary.
    std::function<void(std::string, std::string, std::int32_t)> setStringPointer;

    std::array<std::int32_t, 8> registers() const noexcept;
    void setRegister(std::size_t index, std::int32_t value);

    // A native implementation may request that the script scheduler yield
    // after the call (for example while waiting for SDL input).  This is a
    // scheduler hint, not a PC-98 CPU emulation flag.
    bool yield{};
    std::string yieldReason;
    // Most yielding natives have completed their work and should resume at
    // the following statement. Input natives use this explicit retry seam
    // when they yielded without receiving a choice, so the same call is
    // re-entered after the host supplies one.
    bool repeatOnYield{};
    // The VM is retrying the same source native call after a repeatable yield.
    // This host-only bit lets stateful adapters keep the first-entry owner.
    bool retryingPendingCall{};
};

class NativeApi {
public:
    using Function = std::function<void(PmBasicAbiState&)>;
    using InvocationFilter = std::function<bool(std::string_view)>;
    using InvocationObserver = std::function<void(
        std::string_view, const PmBasicAbiState&, const PmBasicAbiState&, bool)>;

    void registerFunction(std::string name, Function function);
    // Optional explicit fallback for controlled diagnostics only. Production
    // bootstrap never sets one; unknown natives must fail at the VM boundary.
    void setFallback(Function function);
    // Optional read-only seam. The filter sees the normalized native name;
    // the observer receives resolved input state, post-call result state, and
    // whether a registered implementation (rather than fallback) ran.
    void setInvocationObserver(InvocationFilter filter,
                               InvocationObserver observer);
    std::size_t observationFailureCount() const noexcept {
        return observationFailureCount_;
    }
    bool hasFunction(const std::string& name) const;
    bool invoke(const std::string& name, PmBasicAbiState& state) const;

    // Fallback counts are retained for diagnostics/old snapshots, not as
    // permission to ignore unknown production calls.
    const std::map<std::string, std::size_t>& fallbackCallCounts() const noexcept {
        return fallbackCallCounts_;
    }
    void clearFallbackCallCounts() noexcept { fallbackCallCounts_.clear(); }

private:
    std::map<std::string, Function> functions_;
    Function fallback_;
    InvocationFilter invocationFilter_;
    InvocationObserver invocationObserver_;
    mutable std::map<std::string, std::size_t> fallbackCallCounts_;
    mutable std::size_t observationFailureCount_{};
};

} // namespace pm2
