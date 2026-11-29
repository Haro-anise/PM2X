#include "pm2/resource_provider.hpp"

#include "pm2/error.hpp"

#include <algorithm>
#include <cctype>
#include <fstream>
#include <set>
#include <system_error>

namespace pm2 {

ResourceProvider ResourceProvider::open(const std::filesystem::path& gameDirectory) {
    ResourceProvider result;
    result.root_ = std::filesystem::weakly_canonical(gameDirectory);
    if (!std::filesystem::is_directory(result.root_)) {
        throw Error("game path is not a directory: " + gameDirectory.string());
    }
    const auto indexPath = result.findCaseInsensitive("LIBINDEX.DIR");
    if (indexPath.empty()) {
        throw Error("LIBINDEX.DIR not found in " + result.root_.string());
    }
    result.index_ = LogicalResourceIndex::load(indexPath);
    return result;
}

std::filesystem::path ResourceProvider::findCaseInsensitive(const std::string& filename) const {
    const auto wanted = LbxArchive::normalizeName(filename);
    std::error_code error;
    for (const auto& item : std::filesystem::directory_iterator(root_, error)) {
        if (error) {
            break;
        }
        if (item.is_regular_file(error) &&
            LbxArchive::normalizeName(item.path().filename().string()) == wanted) {
            return item.path();
        }
    }
    return {};
}

const LbxArchive& ResourceProvider::archive(const std::string& filename) const {
    const auto key = LbxArchive::normalizeName(filename);
    if (const auto found = archives_.find(key); found != archives_.end()) {
        return *found->second;
    }
    const auto path = findCaseInsensitive(key);
    if (path.empty()) {
        throw Error("resource archive not found: " + key);
    }
    auto loaded = std::make_unique<LbxArchive>(LbxArchive::open(path));
    const auto* value = loaded.get();
    archives_.emplace(key, std::move(loaded));
    return *value;
}

std::optional<ResourceLocation> ResourceProvider::locate(const std::string& logicalName) const {
    return index_.resolve(logicalName);
}

bool ResourceProvider::has(const std::string& logicalName) const {
    try {
        const auto location = locate(logicalName);
        if (!location) {
            return false;
        }
        if (location->archiveName.empty()) {
            return !findCaseInsensitive(location->logicalName).empty();
        }
        return archive(location->archiveName).hasEntry(location->logicalName);
    } catch (const Error&) {
        return false;
    }
}

std::vector<std::uint8_t> ResourceProvider::read(
    const std::string& logicalName,
    std::optional<std::size_t> looseLimit) const {
    const auto location = locate(logicalName);
    if (!location) {
        throw Error("LIBINDEX does not resolve logical resource: " + logicalName);
    }
    if (!location->archiveName.empty()) {
        return archive(location->archiveName).readEntry(location->logicalName);
    }
    const auto path = findCaseInsensitive(location->logicalName);
    if (path.empty()) {
        throw Error("loose resource not found: " + location->logicalName);
    }
    std::ifstream stream(path, std::ios::binary);
    if (!stream) {
        throw Error("loose resource open failed: " + path.string());
    }
    if (looseLimit) {
        const auto count = static_cast<std::streamsize>(*looseLimit);
        if (count < 0 || static_cast<std::size_t>(count) != *looseLimit) {
            throw Error("loose resource read limit exceeds stream range");
        }
        std::vector<std::uint8_t> bytes(*looseLimit);
        if (count != 0) {
            stream.read(reinterpret_cast<char*>(bytes.data()), count);
            if (stream.bad() || (stream.fail() && !stream.eof())) {
                throw Error("loose resource read failed: " + path.string());
            }
            bytes.resize(static_cast<std::size_t>(stream.gcount()));
        }
        return bytes;
    }
    return std::vector<std::uint8_t>(std::istreambuf_iterator<char>(stream),
                                     std::istreambuf_iterator<char>());
}

ResourceValidationReport ResourceProvider::validateManifest() const {
    ResourceValidationReport report;
    const auto manifestPath = findCaseInsensitive("NAMEFILE.EMS");
    if (manifestPath.empty()) {
        report.invalidArchives.push_back("NAMEFILE.EMS is missing");
        return report;
    }
    const auto manifest = readNamefileManifest(manifestPath);
    report.manifestEntries = manifest.size();
    for (const auto& name : manifest) {
        try {
            if (has(name)) {
                ++report.resolvedEntries;
            } else {
                report.missing.push_back(name);
            }
        } catch (const Error& error) {
            report.missing.push_back(name + " (" + error.what() + ")");
        }
    }
    return report;
}

std::vector<std::string> ResourceProvider::listArchiveResources() const {
    std::vector<std::filesystem::path> paths;
    std::error_code error;
    for (const auto& item : std::filesystem::directory_iterator(root_, error)) {
        if (error) {
            throw Error("cannot enumerate resource directory: " + root_.string());
        }
        if (!item.is_regular_file(error)) {
            continue;
        }
        auto extension = item.path().extension().string();
        std::transform(extension.begin(), extension.end(), extension.begin(),
                       [](unsigned char byte) {
                           return static_cast<char>(std::toupper(byte));
                       });
        if (extension == ".LBX") {
            paths.push_back(item.path());
        }
    }
    std::sort(paths.begin(), paths.end());
    std::set<std::string> names;
    for (const auto& path : paths) {
        const auto& loaded = archive(path.filename().string());
        for (const auto& entry : loaded.entries()) {
            names.insert(entry.name);
        }
    }
    return {names.begin(), names.end()};
}

} // namespace pm2
