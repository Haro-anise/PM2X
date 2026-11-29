#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <span>
#include <string>
#include <unordered_map>
#include <vector>

namespace pm2 {

struct Lb4Entry {
    std::string name;
    std::uint32_t offset{};
    std::uint16_t size{};
};

class Lb4Archive {
public:
    static Lb4Archive open(const std::filesystem::path& path);

    const std::filesystem::path& path() const noexcept { return path_; }
    const std::vector<Lb4Entry>& entries() const noexcept { return entries_; }
    bool hasEntry(const std::string& name) const;
    std::span<const std::uint8_t> viewEntry(const std::string& name) const;
    std::span<const std::uint8_t> viewEntry(std::size_t index) const;

private:
    std::filesystem::path path_;
    std::vector<std::uint8_t> bytes_;
    std::vector<Lb4Entry> entries_;
    std::unordered_map<std::string, std::size_t> byName_;
};

} // namespace pm2
