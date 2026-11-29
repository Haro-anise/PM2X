#include "pm2/musha_resources.hpp"

#include "pm2/error.hpp"
#include "pm2/resource_provider.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>

namespace pm2 {
namespace {

constexpr MushaMapDescriptor kE0{
    MushaMapId::E0, "MAPE00.MAP", "MAPE00.ATR", 200, 100, 0x7f,
    {"CIPE00.BNK", "CIPE01.BNK", "CIPE02.BNK", "CIPE03.BNK",
     "CIPE04.BNK", "CIPE05.BNK", "CIPE06.BNK"},
};
constexpr MushaMapDescriptor kW0{
    MushaMapId::W0, "MAPW00.MAP", "MAPW00.ATR", 200, 100, 0x7f,
    {"CIPW00.BNK", "CIPW01.BNK", "CIPW02.BNK", "CIPW03.BNK",
     "CIPW04.BNK", "CIPW05.BNK", "CIPW06.BNK"},
};
constexpr MushaMapDescriptor kS0{
    MushaMapId::S0, "MAPS00.MAP", "MAPS00.ATR", 160, 160, 0x7f,
    {"CIPS00.BNK", "CIPS01.BNK", "CIPS02.BNK", "CIPS03.BNK",
     "CIPS04.BNK", "CIPS05.BNK", "CIPS06.BNK"},
};
constexpr MushaMapDescriptor kN1{
    MushaMapId::N1, "MAPN10.MAP", "MAPN10.ATR", 160, 80, 0x3f,
    {"CIPN10.BNK", "CIPN11.BNK", "CIPN12.BNK", "CIPN13.BNK",
     "CIPN14.BNK", "CIPN15.BNK", ""},
};
constexpr MushaMapDescriptor kN2{
    MushaMapId::N2, "MAPN20.MAP", "MAPN20.ATR", 160, 96, 0x3f,
    {"CIPN20.BNK", "CIPN21.BNK", "CIPN22.BNK", "CIPN23.BNK",
     "CIPN24.BNK", "CIPN25.BNK", ""},
};
constexpr MushaMapDescriptor kN3{
    MushaMapId::N3, "MAPN30.MAP", "MAPN30.ATR", 40, 104, 0x2f,
    {"CIPN30.BNK", "CIPN31.BNK", "CIPN32.BNK", "CIPN33.BNK",
     "", "CIPN35.BNK", ""},
};

[[noreturn]] void sizeError(std::string_view resource,
                            std::size_t actual,
                            std::size_t expected) {
    throw Error("Musha resource size mismatch: " + std::string(resource) +
                " actual=" + std::to_string(actual) +
                " expected=" + std::to_string(expected));
}

} // namespace

const MushaMapDescriptor& musha_map_descriptor(MushaMapId id) {
    switch (id) {
    case MushaMapId::E0: return kE0;
    case MushaMapId::W0: return kW0;
    case MushaMapId::S0: return kS0;
    case MushaMapId::N1: return kN1;
    case MushaMapId::N2: return kN2;
    case MushaMapId::N3: return kN3;
    }
    throw Error("unknown Musha map id");
}

MushaMapResources MushaResourceStore::load(MushaMapId id,
                                           std::uint8_t requested_mask) const {
    const auto& descriptor = musha_map_descriptor(id);
    const auto illegal = static_cast<std::uint8_t>(
        requested_mask & static_cast<std::uint8_t>(~descriptor.legal_bank_mask));
    if (illegal != 0U) {
        throw Error("Musha chip bank mask 0x" + std::to_string(requested_mask) +
                    " requests unavailable bank bits");
    }

    const auto cells = static_cast<std::size_t>(descriptor.width) *
                       static_cast<std::size_t>(descriptor.height);
    const auto mapBytes = resources_.read(std::string(descriptor.map_resource));
    if (mapBytes.size() != cells * 2U) {
        sizeError(descriptor.map_resource, mapBytes.size(), cells * 2U);
    }
    const auto atrBytes = resources_.read(std::string(descriptor.atr_resource));
    if (atrBytes.size() != cells) {
        sizeError(descriptor.atr_resource, atrBytes.size(), cells);
    }

    MushaMapResources result;
    result.descriptor = descriptor;
    result.map_words.resize(cells);
    for (std::size_t index = 0; index < cells; ++index) {
        result.map_words[index] = static_cast<std::uint16_t>(
            static_cast<std::uint16_t>(mapBytes[index * 2U]) |
            static_cast<std::uint16_t>(
                static_cast<std::uint16_t>(mapBytes[index * 2U + 1U]) << 8U));
    }
    result.attributes = atrBytes;

    for (std::size_t bit = 0; bit < descriptor.bank_resources.size(); ++bit) {
        const auto flag = static_cast<std::uint8_t>(1U << bit);
        if ((requested_mask & flag) == 0U) continue;
        const auto resource = descriptor.bank_resources[bit];
        if (resource.empty()) {
            throw Error("Musha descriptor has no resource for requested chip bank bit " +
                        std::to_string(bit));
        }
        auto bytes = resources_.read(std::string(resource));
        if (bytes.size() != 16384U) {
            sizeError(resource, bytes.size(), 16384U);
        }
        if (bit == 5U) result.normal_bank5 = bytes;
        result.banks[bit] = std::move(bytes);
    }
    if ((requested_mask & 0x20U) != 0U) {
        constexpr std::string_view campResource = "CIPC05.BNK";
        auto campBank = resources_.read(std::string(campResource));
        if (campBank.size() != 16384U) {
            sizeError(campResource, campBank.size(), 16384U);
        }
        result.camp_bank5 = std::move(campBank);
    }
    result.loaded_bank_mask = requested_mask;
    return result;
}

MushaMapResources MushaResourceStore::reload_map_data(
    const MushaMapResources& current) const {
    const auto& descriptor = musha_map_descriptor(current.descriptor.id);
    const auto cells = static_cast<std::size_t>(descriptor.width) *
                       static_cast<std::size_t>(descriptor.height);
    const auto mapBytes = resources_.read(std::string(descriptor.map_resource));
    if (mapBytes.size() != cells * 2U) {
        sizeError(descriptor.map_resource, mapBytes.size(), cells * 2U);
    }
    auto result = current;
    result.descriptor = descriptor;
    result.map_words.resize(cells);
    for (std::size_t index = 0; index < cells; ++index) {
        result.map_words[index] = static_cast<std::uint16_t>(
            static_cast<std::uint16_t>(mapBytes[index * 2U]) |
            static_cast<std::uint16_t>(
                static_cast<std::uint16_t>(mapBytes[index * 2U + 1U]) << 8U));
    }
    // WWMUSYA(21) is source-commented as "map data only reload". Preserve
    // the active ATR collision/attribute payload and BNK graphics; only the
    // MAP cell data is refreshed from the retail resource.
    return result;
}

} // namespace pm2
