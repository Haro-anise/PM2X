#include "pm2/resource_index.hpp"

#include "pm2/error.hpp"
#include "pm2/lbx.hpp"

#include <algorithm>
#include <cctype>
#include <fstream>

namespace pm2 {
namespace {

std::string trimAscii(std::string value) {
    const auto nonSpace = [](unsigned char ch) { return ch > ' '; };
    const auto begin = std::find_if(value.begin(), value.end(), nonSpace);
    const auto end = std::find_if(value.rbegin(), value.rend(), nonSpace).base();
    if (begin >= end) {
        return {};
    }
    return {begin, end};
}

struct MatchResult {
    bool matched{};
    std::size_t consumed{};
};

MatchResult matchOriginalIndex(const std::string& raw, const std::string& wanted) {
    if (raw.size() != 11) {
        return {};
    }
    std::size_t source = 0;
    std::size_t input = 0;
    for (std::size_t remaining = 8; remaining > 0; --remaining) {
        const auto pattern = static_cast<unsigned char>(raw[source++]);
        const auto actual = input < wanted.size()
                                ? static_cast<unsigned char>(wanted[input])
                                : static_cast<unsigned char>(0);
        ++input;

        if (pattern <= ' ' && actual <= ' ') {
            return {true, source};
        }
        if (pattern == '*') {
            const auto next = source < raw.size()
                                  ? static_cast<unsigned char>(raw[source])
                                  : static_cast<unsigned char>(0);
            if (next != '.') {
                return {true, source};
            }
            if (input > 0) {
                --input;
            }
            while (input < wanted.size() &&
                   static_cast<unsigned char>(wanted[input]) > ' ' &&
                   wanted[input] != '.') {
                ++input;
            }
            if (input >= wanted.size() || wanted[input] != '.') {
                return {};
            }
            continue;
        }
        if (pattern == '?') {
            if (actual <= ' ') {
                return {};
            }
            continue;
        }
        if (pattern != actual) {
            return {};
        }
    }
    return {true, source};
}

} // namespace

LogicalResourceIndex LogicalResourceIndex::load(const std::filesystem::path& path) {
    std::ifstream stream(path, std::ios::binary);
    if (!stream) {
        throw Error("LIBINDEX open failed: " + path.string());
    }

    LogicalResourceIndex result;
    std::string line;
    std::size_t lineNumber = 0;
    while (std::getline(stream, line)) {
        ++lineNumber;
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        if (line.empty() || static_cast<unsigned char>(line.front()) < ' ' ||
            line.front() == '#') {
            continue;
        }
        if (line.front() == '$') {
            if (line.rfind("$FS", 0) == 0) {
                result.floppySkip_ = true;
            } else if (line.rfind("$LS", 0) == 0) {
                result.librarySkip_ = true;
            }
            continue;
        }
        if (line.size() != 11) {
            throw Error("LIBINDEX data record is not 11 bytes at line " +
                        std::to_string(lineNumber) + ": " + path.string());
        }
        result.records_.push_back({line, lineNumber});
    }
    if (result.records_.empty()) {
        throw Error("LIBINDEX contains no resource records: " + path.string());
    }
    return result;
}

std::optional<ResourceLocation>
LogicalResourceIndex::resolve(const std::string& logicalName) const {
    const auto wanted = LbxArchive::normalizeName(logicalName);
    for (const auto& record : records_) {
        const auto match = matchOriginalIndex(record.raw, wanted);
        if (!match.matched) {
            continue;
        }
        auto archive = trimAscii(record.raw.substr(match.consumed, 10 - match.consumed));
        if (!archive.empty()) {
            archive = LbxArchive::normalizeName(archive) + ".LBX";
        }
        int diskNumber = 0;
        const auto disk = static_cast<unsigned char>(record.raw[10]);
        if (disk >= 'a' && disk <= 'z') {
            diskNumber = static_cast<int>(disk - static_cast<unsigned char>('a')) + 1;
        }
        return ResourceLocation{wanted, archive, diskNumber, record.sourceLine};
    }
    return std::nullopt;
}

std::vector<std::string> readNamefileManifest(const std::filesystem::path& path) {
    std::ifstream stream(path, std::ios::binary);
    if (!stream) {
        throw Error("NAMEFILE.EMS open failed: " + path.string());
    }
    std::vector<unsigned char> data((std::istreambuf_iterator<char>(stream)),
                                    std::istreambuf_iterator<char>());
    std::vector<std::string> names;
    std::size_t position = 0;
    while (position < data.size()) {
        if (data[position] == 0x1aU || data[position] == 0U) {
            break;
        }
        if (data.size() - position < 21) {
            throw Error("NAMEFILE.EMS has a truncated 21-byte record at offset " +
                        std::to_string(position));
        }
        if (data[position + 19] != '\r' || data[position + 20] != '\n') {
            throw Error("NAMEFILE.EMS record lacks CR/LF at offset " +
                        std::to_string(position));
        }
        const auto base = trimAscii(std::string(
            reinterpret_cast<const char*>(data.data() + position), 8));
        const auto extension = trimAscii(std::string(
            reinterpret_cast<const char*>(data.data() + position + 9), 3));
        if (!base.empty()) {
            names.push_back(LbxArchive::normalizeName(
                extension.empty() ? base : base + "." + extension));
        }
        position += 21;
    }
    return names;
}

} // namespace pm2
