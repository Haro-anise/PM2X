#pragma once

#include <filesystem>
#include <map>
#include <string>
#include <vector>

namespace pm2 {

enum class GameEdition {
    Pc98JapaneseOriginal,
    FmTownsJapanese,
    UnknownClassic,
    NotGameDirectory,
};

std::string toString(GameEdition edition);

struct DetectionEvidence {
    GameEdition edition{GameEdition::NotGameDirectory};
    std::string confidence{"UNKNOWN"};
    std::map<std::string, std::string> fileSha256;
    std::vector<std::string> reasons;
};

class VersionDetector {
public:
    static DetectionEvidence detect(const std::filesystem::path& directory);
};

} // namespace pm2
