#include "pm2/script_provider.hpp"

#include "pm2/error.hpp"

#include <algorithm>
#include <cctype>
#include <system_error>
#include <utility>

namespace pm2 {



ScriptProvider::ScriptProvider(ResourceProvider resources,
                               DetectionEvidence detection,
                               ScriptPlatform platform)
    : resources_(std::move(resources)),
      detection_(std::move(detection)),
      platform_(platform) {}

ScriptProvider ScriptProvider::open(const std::filesystem::path& gameDirectory) {
    auto detection = VersionDetector::detect(gameDirectory);
    if (detection.edition == GameEdition::FmTownsJapanese) {
        throw Error("FM TOWNS ZAX decoding is not implemented in this milestone");
    }
    if (detection.edition == GameEdition::NotGameDirectory) {
        throw Error("not a structurally compatible classic PM2 installation");
    }

    const auto platform = ScriptPlatform::Pc98Japanese;

    return ScriptProvider(ResourceProvider::open(gameDirectory),
                          std::move(detection), platform);
}

ScriptDocument ScriptProvider::load(std::string logicalName) const {
    if (logicalName.find('.') == std::string::npos) {
        logicalName += ".TXT";
    }
    const auto encoded = resources_.read(logicalName);
    auto decoded = Pc98PackedScriptDecoder::decode(encoded, platform_);
    ScriptDocument result;
    result.logicalName = LbxArchive::normalizeName(logicalName);
    result.encodedSize = encoded.size();
    result.wasPacked = decoded.wasPacked;
    result.bytes = std::move(decoded.bytes);
    return result;
}

std::vector<std::string> ScriptProvider::listScripts() const {
    std::vector<std::string> result;
    for (const auto& name : resources_.listArchiveResources()) {
        if (name.size() >= 4 && name.substr(name.size() - 4) == ".TXT" &&
            resources_.has(name)) {
            result.push_back(name);
        }
    }
    return result;
}

} // namespace pm2
