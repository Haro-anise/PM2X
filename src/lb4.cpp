#include "pm2/lb4.hpp"

#include "pm2/binary.hpp"
#include "pm2/error.hpp"
#include "pm2/lbx.hpp"

#include <fstream>
#include <limits>

namespace pm2 {

Lb4Archive Lb4Archive::open(const std::filesystem::path& path) {
    Lb4Archive result;
    result.path_ = path;
    std::ifstream stream(path, std::ios::binary);
    if (!stream) {
        throw Error("LB4 open failed: " + path.string());
    }
    result.bytes_ = {std::istreambuf_iterator<char>(stream),
                     std::istreambuf_iterator<char>()};
    const std::span<const std::uint8_t> bytes(result.bytes_);
    if (bytes.size() < 6) {
        throw Error("LB4 is shorter than its six-byte header: " + path.string());
    }
    const auto directorySize = static_cast<std::size_t>(readLe32(bytes, 0, path.string()));
    const auto count = static_cast<std::size_t>(readLe16(bytes, 4, path.string()));
    if (count == 0) {
        throw Error("LB4 contains zero entries: " + path.string());
    }
    if (directorySize > bytes.size() - 6) {
        throw Error("LB4 directory size exceeds file: " + path.string());
    }
    const auto dataOffset = directorySize + 6;
    std::size_t cursor = 6;
    std::size_t payload = dataOffset;
    result.entries_.reserve(count);
    for (std::size_t index = 0; index < count; ++index) {
        if (cursor >= dataOffset) {
            throw Error("LB4 directory ends before all entries: " + path.string());
        }
        const auto length = static_cast<std::size_t>(bytes[cursor++]);
        if (length == 0 || length > dataOffset - cursor ||
            dataOffset - cursor - length < 2) {
            throw Error("LB4 has an invalid filename length at entry " +
                        std::to_string(index));
        }
        std::string name(reinterpret_cast<const char*>(bytes.data() + cursor), length);
        cursor += length;
        const auto size = readLe16(bytes, cursor, path.string());
        cursor += 2;
        if (payload > bytes.size() || static_cast<std::size_t>(size) > bytes.size() - payload) {
            throw Error("LB4 payload exceeds file for entry: " + name);
        }
        Lb4Entry entry{LbxArchive::normalizeName(std::move(name)),
                       static_cast<std::uint32_t>(payload), size};
        result.byName_.try_emplace(entry.name, result.entries_.size());
        result.entries_.push_back(std::move(entry));
        payload += size;
    }
    if (cursor != dataOffset) {
        throw Error("LB4 directory_size does not match parsed directory: " + path.string());
    }
    if (payload != bytes.size()) {
        throw Error("LB4 payload sizes do not exactly cover file: " + path.string());
    }
    return result;
}

bool Lb4Archive::hasEntry(const std::string& name) const {
    return byName_.contains(LbxArchive::normalizeName(name));
}

std::span<const std::uint8_t> Lb4Archive::viewEntry(const std::string& name) const {
    const auto key = LbxArchive::normalizeName(name);
    const auto found = byName_.find(key);
    if (found == byName_.end()) {
        throw Error("LB4 entry not found: " + key + " in " + path_.string());
    }
    return viewEntry(found->second);
}

std::span<const std::uint8_t> Lb4Archive::viewEntry(std::size_t index) const {
    if (index >= entries_.size()) {
        throw Error("LB4 entry index out of range: " + std::to_string(index));
    }
    const auto& entry = entries_[index];
    return std::span<const std::uint8_t>(bytes_).subspan(entry.offset, entry.size);
}

} // namespace pm2
