#include "pm2/wwmusha_adapter.hpp"

#include "pm2/error.hpp"
#include "pm2/musha_contract.hpp"
#include "pm2/musha_runtime.hpp"
#include "pm2/resource_provider.hpp"

#include <cstdint>
#include <string>

namespace pm2 {
namespace {

MushaMapId mapIdFromSource(int value) {
    if (value < static_cast<int>(MushaMapId::E0) ||
        value > static_cast<int>(MushaMapId::N3)) {
        throw Error("WWMUSYA field map id is outside 1..6");
    }
    return static_cast<MushaMapId>(value);
}

void requireActive(const MushaRuntime& runtime, int selector) {
    if (!runtime.active()) {
        throw Error("WWMUSYA selector " + std::to_string(selector) +
                    " requires an active Musha field");
    }
}

} // namespace

WwMushaAdapter::WwMushaAdapter(const ResourceProvider& resources,
                               MushaRuntime& runtime) noexcept
    : resources_(resources), runtime_(runtime) {}

void WwMushaAdapter::dispatch(PmBasicAbiState& state) {
    const auto selectorWord = static_cast<std::uint16_t>(state.ax);
    const auto tableIndex = static_cast<std::uint16_t>(selectorWord - 1U);
    if (tableIndex >= 24U) {
        // WIDMUSYA.ASM decrements AX, compares the unsigned result against
        // its 24-entry jump table, and returns without dispatch when it is
        // out of range. Preserve the post-DEC source word in AX.
        state.ax = tableIndex;
        return;
    }
    const auto selector = static_cast<int>(selectorWord);
    const auto* contract = findWwMushaContract(selector);
    if (contract == nullptr)
        throw Error("WWMUSYA selector table is missing a source entry");
    if (!isWwMushaProductionImplemented(selector)) {
        throw Error("WWMUSYA selector " + std::to_string(selector) +
                    " (" + std::string(contract->name) +
                    ") is not production-implemented");
    }

    switch (selector) {
    case 1: {
        const auto map = mapIdFromSource(state.bx);
        const auto mask = static_cast<std::uint8_t>(state.bp & 0x7f);
        auto loaded = resources_.load(map, mask);
        runtime_.enter(std::move(loaded),
                       MushaInitParams{map, state.cx, state.dx,
                                       state.si, state.di, mask});
        state.ax = 0;
        return;
    }
    case 2:
        runtime_.set_time_budgets(static_cast<std::uint16_t>(state.bx),
                                  static_cast<std::uint16_t>(state.cx));
        // MUSYA_TIME only stores two WORDs and clears AX; dispatcher BP=2.
        state.bp = 2;
        state.ax = 0;
        return;
    case 3: {
        requireActive(runtime_, selector);
        const auto result = runtime_.step(
            MushaStepRequest{static_cast<std::uint8_t>(state.bx), host_tick_, pending_input_,
                             walk_sensitivity_, walk_event_roll_});
        pending_input_.reset();
        if (!result.complete) {
            // The PM-BASIC instruction is retried. Do not publish a fake
            // completion status or ABI snapshot while the field loop is live.
            state.yield = true;
            state.yieldReason = "WWMUSYA field input";
            state.repeatOnYield = true;
            return;
        }
        state.ax = static_cast<int>(result.status);
        state.bx = result.abi.pxx;
        state.cx = result.abi.pyy_base;
        state.dx = result.abi.pdir;
        state.si = result.abi.pgrand;
        if (state.writeVariable) {
            state.writeVariable("SI", state.si);
        }
        state.di = result.abi.original_dir_x;
        state.bp = result.abi.original_dir_y;
        return;
    }
    case 4: {
        requireActive(runtime_, selector);
        if (!runtime_.apply_field_effect(state.bx, host_tick_)) {
            state.yield = true;
            state.yieldReason = "WWMUSYA field effect";
            state.repeatOnYield = true;
            return;
        }
        state.ax = 0;
        return;
    }
    case 5:
        requireActive(runtime_, selector);
        runtime_.relocate(MushaRelocate{state.bx, state.cx, state.dx,
                                        state.si, state.di});
        state.ax = 0;
        return;
    case 6:
        requireActive(runtime_, selector);
        runtime_.set_rpg_mode(true);
        if (state.writeVariable) {
            state.writeVariable("FLAG_MSCINTSW", 0);
            state.writeVariable("PLEAN_MODE", 1);
        }
        state.ax = 0;
        return;
    case 7:
        requireActive(runtime_, selector);
        runtime_.set_rpg_mode(false);
        if (state.writeVariable) {
            state.writeVariable("PLEAN_MODE", 1);
            state.writeVariable("FLAG_MSCINTSW", 1);
        }
        // WIDMUSYA:469-474, VMUSCOR:470-482 leave AX=1.
        state.ax = 1;
        return;
    case 8:
        requireActive(runtime_, selector);
        // Redraw is presentation-only. The host projects the existing runtime
        // state on the next frame; no gameplay state or resource identity moves.
        state.ax = 0;
        return;
    case 9:
        requireActive(runtime_, selector);
        runtime_.reload_resources(resources_);
        state.ax = 0;
        return;
    case 10: {
        requireActive(runtime_, selector);
        const auto map = mapIdFromSource(state.bx);
        const auto mask = static_cast<std::uint8_t>(state.cx & 0x7f);
        // MUSYA_MAPSET takes any source map and bank mask, not only
        // the three pairs present in the recovered RPG scripts. Resource
        // loading already validates which chip banks exist for that map.
        // VIEWMAP MAP_RELOAD tests only bits 0..6 of the source WORD.
        runtime_.select_map(map, mask, resources_);
        state.ax = 0;
        return;
    }
    case 11:
        requireActive(runtime_, selector);
        runtime_.set_fall_effect_length(static_cast<std::uint16_t>(state.bx));
        // CHILD_PROCESS_HEAD copies the header with REP MOVSB.
        state.ax = 1;
        state.cx = 0;
        state.bp = 20;
        return;
    case 13:
        requireActive(runtime_, selector);
        runtime_.shift(MushaShift{state.bx, state.cx, state.dx, state.si, state.di});
        state.ax = 0;
        return;
    case 14:
        requireActive(runtime_, selector);
        runtime_.set_camp_state(state.bx);
        state.ax = 0;
        return;
    case 16:
        requireActive(runtime_, selector);
        // Retail WWMUSYA(16) enters MUSYA_AFTERCAMPLD, which calls only
        // WIDDIRSL_PTLOAD / PT_YAJI_LD. Pc98ScriptSession owns that pattern-bank
        // producer; reloading MAP/ATR/chip banks here changes unrelated field
        // state and is not part of the source contract.
        state.ax = 0;
        return;
    case 12:
        requireActive(runtime_, selector);
        if (state.bx < 0 || state.bx > 3) {
            throw Error("WWMUSYA direction is outside 0..3");
        }
        runtime_.set_direction(static_cast<MushaDirection>(state.bx));
        state.ax = 0;
        return;
    case 17: {
        requireActive(runtime_, selector);
        const auto abi = runtime_.abi_snapshot();
        state.ax = static_cast<int>(runtime_.state().map);
        state.bx = abi.pxx;
        state.cx = abi.pyy_base;
        return;
    }
    case 18:
        {
            const auto phase = static_cast<std::uint8_t>(state.bx);
            if (phase < 1 || phase > 4) {
                state.ax = 17;
                state.bp = 34;
                return;
            }
            requireActive(runtime_, selector);
            runtime_.set_daylight(phase);
        }
        state.ax = 0;
        return;
    case 19:
        requireActive(runtime_, selector);
        runtime_.apply_map_mutation(state.bx);
        state.ax = 0;
        return;
    case 20:
        requireActive(runtime_, selector);
        runtime_.set_guardian_star(state.bx);
        state.ax = 0;
        return;
    case 21:
        requireActive(runtime_, selector);
        runtime_.reload_map_data(resources_);
        state.ax = 0;
        return;
    case 22:
        if (state.writeVariable) {
            state.writeVariable("PLEAN_MODE", 0);
        }
        state.ax = 0;
        return;
    case 23:
        // WIDMUSYA DEC AX and SHL BP,1; MUSYA_TIMEREAD only writes BX.
        state.ax = 22;
        state.bp = 44;
        state.bx = runtime_.remaining_time();
        return;
    case 24:
        // MUSYA_TIMECLEAR writes the saved timer only, no AX reset.
        runtime_.clear_remaining_time();
        state.ax = 23;
        state.bp = 46;
        return;
    default:
        throw Error("WWMUSYA selector " + std::to_string(selector) +
                    " is source-frozen but not migrated to MushaRuntime");
    }
}

} // namespace pm2
