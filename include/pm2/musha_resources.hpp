#pragma once

#include "pm2/musha_types.hpp"

#include <array>
#include <cstdint>
#include <string_view>
#include <vector>

namespace pm2 {

class ResourceProvider;

struct MushaMapDescriptor {
    MushaMapId id{};
    std::string_view map_resource;
    std::string_view atr_resource;
    int width{};
    int height{};
    std::uint8_t legal_bank_mask{};
    std::array<std::string_view, 7> bank_resources{};
};

const MushaMapDescriptor& musha_map_descriptor(MushaMapId id);

struct MushaMapResources {
    MushaMapDescriptor descriptor;
    std::vector<std::uint16_t> map_words;
    std::vector<std::uint8_t> attributes;
    std::array<std::vector<std::uint8_t>, 7> banks;
    std::vector<std::uint8_t> normal_bank5;
    std::vector<std::uint8_t> camp_bank5;
    std::uint8_t loaded_bank_mask{};
};

class MushaResourceStore {
public:
    explicit MushaResourceStore(const ResourceProvider& resources) noexcept
        : resources_(resources) {}

    MushaMapResources load(MushaMapId id, std::uint8_t requested_mask) const;
    // WWMUSYA(21): reload only mutable MAP/ATR data. Existing decoded BNK
    // bytes and bank mask remain exactly as they were for the live field.
    MushaMapResources reload_map_data(const MushaMapResources& current) const;

private:
    const ResourceProvider& resources_;
};

} // namespace pm2
