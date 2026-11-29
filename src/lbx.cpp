#include "pm2/lbx.hpp"

#include "pm2/binary.hpp"
#include "pm2/error.hpp"

#include <algorithm>
#include <cctype>
#include <fstream>
#include <limits>

namespace pm2 {

std::string LbxArchive::normalizeName(std::string name) {
    while (!name.empty() && (name.back() == '\0' || name.back() == ' ')) {
        name.pop_back();
    }
    std::transform(name.begin(), name.end(), name.begin(), [](unsigned char ch) {
        return static_cast<char>(std::toupper(ch));
    });
    return name;
}

LbxArchive LbxArchive::open(const std::filesystem::path& path) {
    LbxArchive result;
    result.path_ = path;

    std::ifstream stream(path, std::ios::binary);
    if (!stream) {
        throw Error("LBX open failed: " + path.string());
    }
    stream.seekg(0, std::ios::end);
    const auto end = stream.tellg();
    if (end < 6) {
        throw Error("LBX is shorter than its six-byte trailer: " + path.string());
    }
    stream.seekg(0, std::ios::beg);
    result.bytes_.resize(static_cast<std::size_t>(end));
    stream.read(reinterpret_cast<char*>(result.bytes_.data()),
                static_cast<std::streamsize>(result.bytes_.size()));
    if (!stream) {
        throw Error("LBX read failed: " + path.string());
    }

    const std::span<const std::uint8_t> data(result.bytes_);
    const auto trailer = data.size() - 6;
    const auto count = readLe16(data, trailer, path.string());
    const auto tocOffset = static_cast<std::size_t>(
        readLe32(data, trailer + 2, path.string()));
    constexpr std::size_t entrySize = 20;

    if (count == 0) {
        throw Error("LBX contains zero entries: " + path.string());
    }
    if (count > (std::numeric_limits<std::size_t>::max() / entrySize)) {
        throw Error("LBX entry count overflows host size: " + path.string());
    }
    const auto tocSize = static_cast<std::size_t>(count) * entrySize;
    if (tocOffset > trailer || tocSize > trailer - tocOffset ||
        tocOffset + tocSize != trailer) {
        throw Error("LBX TOC does not exactly precede trailer: " + path.string());
    }

    result.entries_.reserve(count);
    for (std::size_t i = 0; i < count; ++i) {
        const auto pos = tocOffset + i * entrySize;
        std::string rawName(reinterpret_cast<const char*>(data.data() + pos), 12);
        LbxEntry entry;
        entry.name = normalizeName(std::move(rawName));
        entry.offset = readLe32(data, pos + 12, path.string());
        entry.size = readLe32(data, pos + 16, path.string());
        if (entry.name.empty()) {
            throw Error("LBX entry has an empty name at index " + std::to_string(i) +
                        ": " + path.string());
        }
        const auto offset = static_cast<std::size_t>(entry.offset);
        const auto size = static_cast<std::size_t>(entry.size);
        if (offset > tocOffset || size > tocOffset - offset) {
            throw Error("LBX entry exceeds payload bounds: " + entry.name +
                        " in " + path.string());
        }
        // Consolidated DOS archives legitimately contain duplicate names from
        // multiple PC-98 source archives. FLIBREAD.ASM performs a forward
        // linear search, so compatibility requires first-entry-wins lookup.
        result.byName_.try_emplace(entry.name, i);
        result.entries_.push_back(std::move(entry));
    }
    return result;
}

bool LbxArchive::hasEntry(const std::string& logicalName) const {
    return byName_.contains(normalizeName(logicalName));
}

std::span<const std::uint8_t> LbxArchive::viewEntry(const std::string& logicalName) const {
    const auto normalized = normalizeName(logicalName);
    const auto found = byName_.find(normalized);
    if (found == byName_.end()) {
        throw Error("LBX entry not found: " + normalized + " in " + path_.string());
    }
    const auto& entry = entries_[found->second];
    return std::span<const std::uint8_t>(bytes_).subspan(entry.offset, entry.size);
}

std::span<const std::uint8_t> LbxArchive::viewEntry(std::size_t index) const {
    if (index >= entries_.size()) {
        throw Error("LBX entry index is out of range: " + std::to_string(index) +
                    " in " + path_.string());
    }
    const auto& entry = entries_[index];
    return std::span<const std::uint8_t>(bytes_).subspan(entry.offset, entry.size);
}

std::vector<std::uint8_t> LbxArchive::readEntry(const std::string& logicalName) const {
    const auto view = viewEntry(logicalName);
    return {view.begin(), view.end()};
}

} // namespace pm2
