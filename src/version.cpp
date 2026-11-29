#include "pm2/version.hpp"

#include "pm2/sha256.hpp"

#include <algorithm>
#include <cctype>
#include <system_error>

namespace pm2 {
namespace {

std::filesystem::path findFile(const std::filesystem::path& directory,
                               const std::string& wanted) {
    std::error_code error;
    if (!std::filesystem::is_directory(directory, error)) {
        return {};
    }
    auto normalize = [](std::string text) {
        std::transform(text.begin(), text.end(), text.begin(), [](unsigned char ch) {
            return static_cast<char>(std::toupper(ch));
        });
        return text;
    };
    const auto key = normalize(wanted);
    for (const auto& item : std::filesystem::directory_iterator(directory, error)) {
        if (error) {
            return {};
        }
        if (item.is_regular_file(error) && normalize(item.path().filename().string()) == key) {
            return item.path();
        }
    }
    return {};
}

void hashIfPresent(DetectionEvidence& evidence,
                   const std::filesystem::path& directory,
                   const std::string& filename) {
    const auto path = findFile(directory, filename);
    if (!path.empty()) {
        evidence.fileSha256.emplace(filename, sha256File(path));
    }
}

} // namespace

std::string toString(GameEdition edition) {
    switch (edition) {
    case GameEdition::Pc98JapaneseOriginal: return "PC98_JP_ORIGINAL";
    case GameEdition::FmTownsJapanese: return "FMTOWNS_JP";
    case GameEdition::UnknownClassic: return "UNKNOWN_CLASSIC";
    case GameEdition::NotGameDirectory: return "NOT_GAME_DIRECTORY";
    }
    return "NOT_GAME_DIRECTORY";
}

DetectionEvidence VersionDetector::detect(const std::filesystem::path& directory) {
    DetectionEvidence result;
    if (!std::filesystem::is_directory(directory)) {
        result.reasons.push_back("path is not a directory");
        return result;
    }

    hashIfPresent(result, directory, "LIBINDEX.DIR");
    hashIfPresent(result, directory, "SS.LBX");
    hashIfPresent(result, directory, "TXRT.LBX");
    hashIfPresent(result, directory, "MAIN.EXP");
    hashIfPresent(result, directory, "ZAX.LB4");

    const auto get = [&result](const std::string& name) -> std::string {
        const auto it = result.fileSha256.find(name);
        return it == result.fileSha256.end() ? std::string{} : it->second;
    };

    constexpr auto pc98Txrt = "a8af38bf86237ed1c33ac93e5257d8afe92644421493b9f37597ab982daee918";
    constexpr auto pc98Index = "99168de3727bf3b546384a84d28df8c3c87f506e368bc740fa7c9fd1763e32e8";
    constexpr auto townsMain = "835640549ec6339d1b81b587104d90fa2d9f64e2c3f41f5c050d42f5f9286025";
    constexpr auto townsZax = "3f1d48c272974c52cc1cd1372fbdae4b92f685c7956db6a3ebcac6bc799b96fc";

    if (get("MAIN.EXP") == townsMain && get("ZAX.LB4") == townsZax) {
        result.edition = GameEdition::FmTownsJapanese;
        result.confidence = "CONFIRMED";
        result.reasons.push_back("MAIN.EXP and ZAX.LB4 match the supplied official FM TOWNS installation");
        return result;
    }
    const auto indexHash = get("LIBINDEX.DIR");
    if (indexHash == pc98Index) {

        const bool originalText = get("TXRT.LBX") == pc98Txrt;
        result.edition = originalText ? GameEdition::Pc98JapaneseOriginal : GameEdition::UnknownClassic;
        result.confidence = originalText ? "CONFIRMED" : "LIKELY";
        result.reasons.push_back(originalText
            ? "LIBINDEX.DIR and TXRT.LBX match the supplied PC-9801 original"
            : "PC-9801 LIBINDEX.DIR matches; TXRT.LBX is changed or absent");
        return result;
    }


    if (!findFile(directory, "LIBINDEX.DIR").empty() &&
        !findFile(directory, "NAMEFILE.EMS").empty()) {
        result.edition = GameEdition::UnknownClassic;
        result.confidence = "LIKELY";
        result.reasons.push_back("classic resource index and manifest are present; exact hashes are unknown");
        return result;
    }
    if (!findFile(directory, "MAIN.EXP").empty() && !findFile(directory, "ZAX.LB4").empty()) {
        result.edition = GameEdition::UnknownClassic;
        result.confidence = "LIKELY";
        result.reasons.push_back("FM-style executable and ZAX archive are present; exact hashes are unknown");
        return result;
    }

    result.reasons.push_back("required classic installation markers were not found");
    return result;
}

} // namespace pm2

