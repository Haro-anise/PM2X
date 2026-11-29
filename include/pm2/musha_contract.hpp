#pragma once

#include <string_view>

namespace pm2 {

enum class MushaCompletionKind {
    Immediate,
    TimedInput,
    Interactive,
};

enum class MushaContractStatus {
    Frozen,
    Partial,
};

struct WwMushaContract {
    int selector{};
    int retail_calls{};
    int min_arity{};
    int max_arity{};
    MushaCompletionKind completion{MushaCompletionKind::Immediate};
    MushaContractStatus status{MushaContractStatus::Frozen};
    std::string_view name;
};

const WwMushaContract* findWwMushaContract(int selector) noexcept;
bool isWwMushaProductionImplemented(int selector) noexcept;

} // namespace pm2
