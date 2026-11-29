#pragma once

#include "pm2/musha_resources.hpp"
#include "pm2/musha_types.hpp"
#include "pm2/native_api.hpp"

#include <cstdint>
#include <functional>
#include <optional>
#include <utility>

namespace pm2 {

class MushaRuntime;
class ResourceProvider;

class WwMushaAdapter {
public:
    WwMushaAdapter(const ResourceProvider& resources, MushaRuntime& runtime) noexcept;

    void dispatch(PmBasicAbiState& state);
    void set_host_tick(std::uint64_t tick) noexcept { host_tick_ = tick; }
    void submit_input(MushaInputFrame input) { pending_input_ = input; }
    void clear_pending_input() noexcept { pending_input_.reset(); }
    void set_walk_event_context(int sensitivity,
                                std::function<int()> random_roll) {
        walk_sensitivity_ = sensitivity;
        walk_event_roll_ = std::move(random_roll);
    }

private:
    MushaResourceStore resources_;
    MushaRuntime& runtime_;
    std::uint64_t host_tick_{};
    std::optional<MushaInputFrame> pending_input_;
    int walk_sensitivity_{};
    std::function<int()> walk_event_roll_;
};

} // namespace pm2
