#pragma once

#include <cstdint>
#include <filesystem>
#include <span>
#include <string>
#include <unordered_map>
#include <vector>

namespace pm2 {

struct LbxEntry {
    std::string name;
    std::uint32_t offset{};
    std::uint32_t size{};
};

class LbxArchive {
public:
    static LbxArchive open(const std::filesystem::path& path);

    const std::filesystem::path& path() const noexcept { return path_; }
    const std::vector<LbxEntry>& entries() const noexcept { return entries_; }
    bool hasEntry(const std::string& logicalName) const;
    std::span<const std::uint8_t> viewEntry(const std::string& logicalName) const;
    std::span<const std::uint8_t> viewEntry(std::size_t index) const;
    std::vector<std::uint8_t> readEntry(const std::string& logicalName) const;

    static std::string normalizeName(std::string name);

private:
    std::filesystem::path path_;
    std::vector<std::uint8_t> bytes_;
    std::vector<LbxEntry> entries_;
    std::unordered_map<std::string, std::size_t> byName_;
};

} // namespace pm2
