#include "pm2/musha_contract.hpp"

#include <array>
#include <cstddef>

namespace pm2 {
namespace {

struct Entry {
    WwMushaContract contract;
    bool productionImplemented;
};

constexpr std::array<Entry, 24> kContracts{{
    {{1, 4, 7, 7, MushaCompletionKind::Immediate, MushaContractStatus::Frozen, "field init/load"}, true},
    {{2, 1, 3, 3, MushaCompletionKind::Immediate, MushaContractStatus::Frozen, "day/night timer budgets"}, true},
    {{3, 11, 2, 2, MushaCompletionKind::TimedInput, MushaContractStatus::Frozen, "field step/input poll"}, true},
    {{4, 51, 2, 2, MushaCompletionKind::TimedInput, MushaContractStatus::Frozen, "map movement/effect"}, true},
    {{5, 19, 6, 6, MushaCompletionKind::Immediate, MushaContractStatus::Frozen, "relocate"}, true},
    {{6, 34, 1, 1, MushaCompletionKind::Immediate, MushaContractStatus::Frozen, "RPG mode"}, true},
    {{7, 61, 1, 1, MushaCompletionKind::Immediate, MushaContractStatus::Frozen, "normal mode"}, true},
    {{8, 71, 2, 2, MushaCompletionKind::Immediate, MushaContractStatus::Frozen, "redraw"}, true},
    {{9, 37, 1, 1, MushaCompletionKind::Immediate, MushaContractStatus::Frozen, "post-battle reload"}, true},
    {{10, 9, 3, 3, MushaCompletionKind::Immediate, MushaContractStatus::Frozen, "map family/resource switch"}, true},
    {{11, 5, 2, 2, MushaCompletionKind::Immediate, MushaContractStatus::Frozen, "waterfall/effect length"}, true},
    {{12, 51, 2, 2, MushaCompletionKind::Immediate, MushaContractStatus::Frozen, "girl facing"}, true},
    {{13, 66, 6, 6, MushaCompletionKind::TimedInput, MushaContractStatus::Frozen, "map shift"}, true},
    {{14, 3, 2, 2, MushaCompletionKind::Immediate, MushaContractStatus::Frozen, "camp display/state"}, true},
    {{15, 10, 4, 6, MushaCompletionKind::Interactive, MushaContractStatus::Frozen, "map-side selection"}, true},
    {{16, 3, 1, 1, MushaCompletionKind::Immediate, MushaContractStatus::Frozen, "post-camp reload"}, true},
    {{17, 13, 1, 1, MushaCompletionKind::Immediate, MushaContractStatus::Frozen, "status query"}, true},
    {{18, 11, 2, 2, MushaCompletionKind::TimedInput, MushaContractStatus::Frozen, "day/night operation"}, true},
    {{19, 30, 2, 2, MushaCompletionKind::Immediate, MushaContractStatus::Frozen, "persistent map mutation"}, true},
    {{20, 1, 2, 2, MushaCompletionKind::Immediate, MushaContractStatus::Frozen, "guardian-star setter"}, true},
    {{21, 8, 1, 1, MushaCompletionKind::Immediate, MushaContractStatus::Frozen, "map data reload"}, true},
    {{22, 1, 1, 1, MushaCompletionKind::Immediate, MushaContractStatus::Frozen, "clear all modes"}, true},
    {{23, 1, 1, 1, MushaCompletionKind::Immediate, MushaContractStatus::Frozen, "remaining-time query"}, true},
    {{24, 3, 1, 1, MushaCompletionKind::Immediate, MushaContractStatus::Frozen, "remaining-time clear"}, true},
}};

} // namespace

const WwMushaContract* findWwMushaContract(int selector) noexcept {
    if (selector < 1 || selector > static_cast<int>(kContracts.size())) {
        return nullptr;
    }
    return &kContracts[static_cast<std::size_t>(selector - 1)].contract;
}

bool isWwMushaProductionImplemented(int selector) noexcept {
    if (selector < 1 || selector > static_cast<int>(kContracts.size())) {
        return false;
    }
    return kContracts[static_cast<std::size_t>(selector - 1)].productionImplemented;
}

} // namespace pm2
