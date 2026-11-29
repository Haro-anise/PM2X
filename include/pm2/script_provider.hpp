#pragma once

#include "pm2/resource_provider.hpp"
#include "pm2/script_decoder.hpp"
#include "pm2/version.hpp"

#include <cstddef>
#include <filesystem>
#include <string>
#include <vector>

namespace pm2 {

struct ScriptDocument {
    std::string logicalName;
    std::vector<std::uint8_t> bytes;
    std::size_t encodedSize{};
    bool wasPacked{};
};

class ScriptProvider {
public:
    static ScriptProvider open(const std::filesystem::path& gameDirectory);

    ScriptDocument load(std::string logicalName) const;
    std::vector<std::string> listScripts() const;

    GameEdition edition() const noexcept { return detection_.edition; }
    ScriptPlatform platform() const noexcept { return platform_; }
    const DetectionEvidence& detection() const noexcept { return detection_; }
    const ResourceProvider& resources() const noexcept { return resources_; }

private:
    ScriptProvider(ResourceProvider resources,
                   DetectionEvidence detection,
                   ScriptPlatform platform);

    ResourceProvider resources_;
    DetectionEvidence detection_;
    ScriptPlatform platform_{ScriptPlatform::Pc98Japanese};
};

} // namespace pm2
