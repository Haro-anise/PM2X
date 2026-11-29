#pragma once

#include "pm2/lbx.hpp"
#include "pm2/resource_index.hpp"

#include <filesystem>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace pm2 {

struct ResourceValidationReport {
    std::size_t manifestEntries{};
    std::size_t resolvedEntries{};
    std::vector<std::string> missing;
    std::vector<std::string> invalidArchives;
};

class ResourceProvider {
public:
    static ResourceProvider open(const std::filesystem::path& gameDirectory);

    bool has(const std::string& logicalName) const;
    // A loose-file read may be bounded by the destination. Archive entries
    // always use the length in their directory.
    std::vector<std::uint8_t> read(
        const std::string& logicalName,
        std::optional<std::size_t> looseLimit = std::nullopt) const;
    std::optional<ResourceLocation> locate(const std::string& logicalName) const;
    ResourceValidationReport validateManifest() const;
    std::vector<std::string> listArchiveResources() const;

    const LogicalResourceIndex& index() const noexcept { return index_; }
    const std::filesystem::path& root() const noexcept { return root_; }

private:
    std::filesystem::path findCaseInsensitive(const std::string& filename) const;
    const LbxArchive& archive(const std::string& filename) const;

    std::filesystem::path root_;
    LogicalResourceIndex index_;
    mutable std::map<std::string, std::unique_ptr<LbxArchive>> archives_;
};

} // namespace pm2
