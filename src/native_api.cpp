#include "pm2/native_api.hpp"

#include "pm2/error.hpp"

#include <algorithm>
#include <cctype>
#include <utility>

namespace pm2 {
namespace {

std::string normalize(std::string name) {
    std::transform(name.begin(), name.end(), name.begin(), [](unsigned char byte) {
        return static_cast<char>(std::toupper(byte));
    });
    return name;
}

} // namespace

std::array<std::int32_t, 8> PmBasicAbiState::registers() const noexcept {
    return {ax, bx, cx, dx, si, di, bp, es};
}

void PmBasicAbiState::setRegister(std::size_t index, std::int32_t value) {
    switch (index) {
    case 0: ax = value; break;
    case 1: bx = value; break;
    case 2: cx = value; break;
    case 3: dx = value; break;
    case 4: si = value; break;
    case 5: di = value; break;
    case 6: bp = value; break;
    case 7: es = value; break;
    default: throw Error("PM-BASIC ABI has only eight argument registers");
    }
}

void NativeApi::registerFunction(std::string name, Function function) {
    if (!function) {
        throw Error("cannot register an empty native function");
    }
    functions_[normalize(std::move(name))] = std::move(function);
}

void NativeApi::setFallback(Function function) {
    if (!function) {
        throw Error("cannot install an empty native fallback");
    }
    fallback_ = std::move(function);
}

void NativeApi::setInvocationObserver(InvocationFilter filter,
                                      InvocationObserver observer) {
    if (!filter || !observer) {
        invocationFilter_ = {};
        invocationObserver_ = {};
        return;
    }
    invocationFilter_ = std::move(filter);
    invocationObserver_ = std::move(observer);
}

bool NativeApi::hasFunction(const std::string& name) const {
    return functions_.contains(normalize(name));
}

bool NativeApi::invoke(const std::string& name, PmBasicAbiState& state) const {
    const auto normalizedName = normalize(name);
    bool observe = false;
    if (invocationFilter_ && invocationObserver_) {
        try {
            observe = invocationFilter_(normalizedName);
        } catch (...) {
            ++observationFailureCount_;
        }
    }
    PmBasicAbiState before;
    if (observe) {
        try {
            before = state;
        } catch (...) {
            ++observationFailureCount_;
            observe = false;
        }
    }

    const auto found = functions_.find(normalizedName);
    bool handlerResolved = false;
    if (found != functions_.end()) {
        found->second(state);
        handlerResolved = true;
    } else if (fallback_) {
        ++fallbackCallCounts_[normalize(name)];
        fallback_(state);
    } else {
        return false;
    }

    if (observe) {
        try {
            invocationObserver_(normalizedName, before, state, handlerResolved);
        } catch (...) {
            ++observationFailureCount_;
        }
    }
    return true;
}

} // namespace pm2
