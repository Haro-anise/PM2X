#pragma once

#include <cstddef>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace pm2 {

struct ResourceLocation {
    std::string logicalName;
    std::string archiveName;
    int diskNumber{};
    std::size_t sourceLine{};
};

struct ResourceIndexRecord {
    std::string raw;
    std::size_t sourceLine{};
};

class LogicalResourceIndex {
public:
    static LogicalResourceIndex load(const std::filesystem::path& path);

    std::optional<ResourceLocation> resolve(const std::string& logicalName) const;
    const std::vector<ResourceIndexRecord>& records() const noexcept { return records_; }
    bool floppySkip() const noexcept { return floppySkip_; }
    bool librarySkip() const noexcept { return librarySkip_; }

private:
    std::vector<ResourceIndexRecord> records_;
    bool floppySkip_{};
    bool librarySkip_{};
};

std::vector<std::string> readNamefileManifest(const std::filesystem::path& path);

} // namespace pm2

