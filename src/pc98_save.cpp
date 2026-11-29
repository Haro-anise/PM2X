#include "pm2/pc98_save.hpp"

#include "pm2/binary.hpp"
#include "pm2/error.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <fstream>
#include <iterator>
#include <optional>

namespace pm2 {
namespace {

std::uint16_t readSpan16(std::span<const std::uint8_t> bytes,
                         std::size_t offset) noexcept {
    return static_cast<std::uint16_t>(bytes[offset]) |
           static_cast<std::uint16_t>(bytes[offset + 1U] << 8U);
}

std::uint16_t read16(const std::vector<std::uint8_t>& bytes, std::size_t offset) {
    return readLe16(bytes, offset, "classic PM2 save");
}

std::uint32_t read32(const std::vector<std::uint8_t>& bytes, std::size_t offset) {
    return readLe32(bytes, offset, "classic PM2 save");
}

void write16(std::vector<std::uint8_t>& bytes, std::size_t offset,
             std::uint16_t value) {
    bytes[offset] = static_cast<std::uint8_t>(value & 0xffU);
    bytes[offset + 1] = static_cast<std::uint8_t>(value >> 8U);
}

void write32(std::vector<std::uint8_t>& bytes, std::size_t offset,
             std::uint32_t value) {
    for (unsigned shift = 0; shift < 32; shift += 8) {
        bytes[offset + shift / 8U] =
            static_cast<std::uint8_t>((value >> shift) & 0xffU);
    }
}

void initializeCanonicalLayout(std::vector<std::uint8_t>& bytes) {
    write16(bytes, Pc98SaveOffsets::headerProfileLength, 44);
    write16(bytes, Pc98SaveOffsets::parameterTableCount, 10);
    write16(bytes, Pc98SaveOffsets::baseBlockLength, 10);
    write16(bytes, Pc98SaveOffsets::technicalBlockLength, 45);
    write16(bytes, Pc98SaveOffsets::moneyBlockLength, 2);
    write16(bytes, Pc98SaveOffsets::profileBlockLength, 19);
    write16(bytes, Pc98SaveOffsets::battleBlockLength, 5);
    write16(bytes, Pc98SaveOffsets::statusBlockLength, 22);
    write16(bytes, Pc98SaveOffsets::counterBlockLength, 161);
    write16(bytes, Pc98SaveOffsets::hiddenBlockLength, 7);
    write16(bytes, Pc98SaveOffsets::eventBlockLength, 147);
    write16(bytes, Pc98SaveOffsets::calendarBlockLength, 14);

    for (const auto offset : {
             Pc98SaveOffsets::liveDaughterName - 2U,
             Pc98SaveOffsets::liveDaughterNameSecondary - 2U,
             Pc98SaveOffsets::liveFamilyName - 2U,
             Pc98SaveOffsets::liveFamilyNameSecondary - 2U,
         }) {
        write16(bytes, offset,
                static_cast<std::uint16_t>(Pc98SaveOffsets::fixedNameLength));
    }

    const auto initializeItemStrings = [&bytes](std::size_t record) {
        write16(bytes, record + 4U,
                static_cast<std::uint16_t>(Pc98SaveOffsets::itemNameLength));
        write16(bytes, record + 22U,
                static_cast<std::uint16_t>(Pc98SaveOffsets::itemProgramLength));
        write16(bytes, record + 88U,
                static_cast<std::uint16_t>(Pc98SaveOffsets::itemHelpLength));
    };
    initializeItemStrings(Pc98SaveOffsets::dressRecord);
    initializeItemStrings(Pc98SaveOffsets::equipmentRecord);
    initializeItemStrings(Pc98SaveOffsets::armsRecord);
    write16(bytes, Pc98SaveOffsets::itemDimension,
            static_cast<std::uint16_t>(Pc98SaveOffsets::itemRecordCount));
    for (std::size_t index = 0; index < Pc98SaveOffsets::itemRecordCount; ++index) {
        const auto record = Pc98SaveOffsets::itemRecords +
                            index * Pc98SaveOffsets::itemRecordSize;
        write16(bytes, record + 6U,
                static_cast<std::uint16_t>(Pc98SaveOffsets::itemNameLength));
        write16(bytes, record + 24U,
                static_cast<std::uint16_t>(Pc98SaveOffsets::itemProgramLength));
        write16(bytes, record + 90U,
                static_cast<std::uint16_t>(Pc98SaveOffsets::itemHelpLength));
    }
    write16(bytes, Pc98SaveOffsets::healthCareLength,
            static_cast<std::uint16_t>(Pc98SaveOffsets::healthCareSize));
}

bool hasCanonicalLayout(std::span<const std::uint8_t> bytes) noexcept {
    const auto wordIs = [bytes](std::size_t offset, std::uint16_t value) {
        return readSpan16(bytes, offset) == value;
    };
    if (!wordIs(Pc98SaveOffsets::headerProfileLength, 44) ||
        !wordIs(Pc98SaveOffsets::parameterTableCount, 10) ||
        !wordIs(Pc98SaveOffsets::baseBlockLength, 10) ||
        !wordIs(Pc98SaveOffsets::technicalBlockLength, 45) ||
        !wordIs(Pc98SaveOffsets::moneyBlockLength, 2) ||
        !wordIs(Pc98SaveOffsets::profileBlockLength, 19) ||
        !wordIs(Pc98SaveOffsets::battleBlockLength, 5) ||
        !wordIs(Pc98SaveOffsets::statusBlockLength, 22) ||
        !wordIs(Pc98SaveOffsets::counterBlockLength, 161) ||
        !wordIs(Pc98SaveOffsets::hiddenBlockLength, 7) ||
        !wordIs(Pc98SaveOffsets::eventBlockLength, 147) ||
        !wordIs(Pc98SaveOffsets::calendarBlockLength, 14) ||
        !wordIs(Pc98SaveOffsets::itemDimension,
                static_cast<std::uint16_t>(Pc98SaveOffsets::itemRecordCount))) {
        return false;
    }
    for (const auto offset : {
             Pc98SaveOffsets::liveDaughterName - 2U,
             Pc98SaveOffsets::liveDaughterNameSecondary - 2U,
             Pc98SaveOffsets::liveFamilyName - 2U,
             Pc98SaveOffsets::liveFamilyNameSecondary - 2U,
         }) {
        if (!wordIs(offset,
                    static_cast<std::uint16_t>(Pc98SaveOffsets::fixedNameLength))) {
            return false;
        }
    }
    const auto itemStringsAreCanonical = [&wordIs](std::size_t record,
                                                    bool inventory) {
        const auto nameLength = inventory ? 6U : 4U;
        const auto programLength = inventory ? 24U : 22U;
        const auto helpLength = inventory ? 90U : 88U;
        return wordIs(record + nameLength,
                      static_cast<std::uint16_t>(Pc98SaveOffsets::itemNameLength)) &&
               wordIs(record + programLength,
                      static_cast<std::uint16_t>(Pc98SaveOffsets::itemProgramLength)) &&
               wordIs(record + helpLength,
                      static_cast<std::uint16_t>(Pc98SaveOffsets::itemHelpLength));
    };
    if (!itemStringsAreCanonical(Pc98SaveOffsets::dressRecord, false) ||
        !itemStringsAreCanonical(Pc98SaveOffsets::equipmentRecord, false) ||
        !itemStringsAreCanonical(Pc98SaveOffsets::armsRecord, false)) {
        return false;
    }
    for (std::size_t index = 0; index < Pc98SaveOffsets::itemRecordCount; ++index) {
        if (!itemStringsAreCanonical(Pc98SaveOffsets::itemRecords +
                                         index * Pc98SaveOffsets::itemRecordSize,
                                     true)) {
            return false;
        }
    }
    return true;
}

bool isSourceLegacyHeader(std::span<const std::uint8_t> bytes) noexcept {
    if (bytes.size() < Pc98SaveOffsets::magicLength ||
        bytes[Pc98SaveOffsets::magicLength - 1U] != 0) {
        return false;
    }
    static constexpr std::array<std::string_view, 2> versions{
        "PM2/ver1.00", "PM2/ver1.01",
    };
    return std::any_of(versions.begin(), versions.end(), [bytes](auto version) {
        return std::equal(version.begin(), version.end(), bytes.begin());
    });
}

// DKLOAD zero-fills its read area. A missing length therefore behaves
// like length zero; LOD_STRING_CK also skips a marker of 1000 or more.
// Short recorded prefixes are valid if they fit the native 16-byte field.
std::optional<std::size_t> healthCarePrefixSize(
    std::span<const std::uint8_t> bytes, std::size_t offset) noexcept {
    if (bytes.size() == offset) return 0;
    if (bytes.size() < offset + 2U) return std::nullopt;
    const auto length = readSpan16(bytes, offset);
    if (length >= 1000U) return 0;
    if (length > Pc98SaveOffsets::healthCareSize ||
        length > bytes.size() - offset - 2U) return std::nullopt;
    return length;
}

std::optional<std::size_t> normalizeSourceLegacySave(
    std::span<const std::uint8_t> source, std::vector<std::uint8_t>& normalized) {
    source = source.first(std::min(source.size(),
                                   Pc98SaveFile::sourceLoadBufferSize));
    constexpr auto oldHeaderSize = Pc98SaveOffsets::magicLength;
    constexpr auto newHeaderSize = Pc98SaveOffsets::parameterTableCount;
    constexpr auto parameterDataSize =
        Pc98SaveOffsets::healthCareLength - newHeaderSize;
    constexpr auto oldTrailerOffset = oldHeaderSize + parameterDataSize;
    if (source.size() < oldTrailerOffset) return std::nullopt;
    const auto healthCareBytes = healthCarePrefixSize(source, oldTrailerOffset);
    if (!healthCareBytes) return std::nullopt;

    normalized.assign(Pc98SaveOffsets::serializedSize, 0);
    const auto magic = Pc98SaveFile::magicText();
    std::copy(magic.begin(), magic.end(), normalized.begin());
    write16(normalized, Pc98SaveOffsets::headerProfileLength, 44);
    std::copy_n(source.begin() + oldHeaderSize, parameterDataSize,
                normalized.begin() + newHeaderSize);
    if (*healthCareBytes != 0) {
        std::copy_n(source.begin() + oldTrailerOffset + 2U, *healthCareBytes,
                    normalized.begin() + Pc98SaveOffsets::healthCare);
    }
    return hasCanonicalLayout(normalized) ? healthCareBytes : std::nullopt;
}

template <typename Array>
void copyField(Array& destination, const std::vector<std::uint8_t>& source,
               std::size_t offset) {
    std::copy_n(source.begin() + static_cast<std::ptrdiff_t>(offset),
                destination.size(), destination.begin());
}

template <typename Array>
void writeField(std::vector<std::uint8_t>& destination, std::size_t offset,
                const Array& source) {
    std::copy(source.begin(), source.end(),
              destination.begin() + static_cast<std::ptrdiff_t>(offset));
}

template <std::size_t Count>
std::array<std::uint16_t, Count> readCounters(const std::vector<std::uint8_t>& bytes,
                                               std::size_t offset) {
    std::array<std::uint16_t, Count> result{};
    for (std::size_t index = 0; index < Count; ++index) {
        result[index] = read16(bytes, offset + index * 2U);
    }
    return result;
}

template <std::size_t Count>
void writeCounters(std::vector<std::uint8_t>& bytes, std::size_t offset,
                   const std::array<std::uint16_t, Count>& values) {
    for (std::size_t index = 0; index < Count; ++index) {
        write16(bytes, offset + index * 2U, values[index]);
    }
}

} // namespace

bool Pc98SaveFile::isCompatible(std::span<const std::uint8_t> bytes) noexcept {
    if (bytes.size() < Pc98SaveOffsets::magicLength) {
        return false;
    }
    const auto magic = magicText();
    if (std::equal(magic.begin(), magic.end(), bytes.begin()) &&
        bytes[magic.size()] == 0) {
        return bytes.size() >= Pc98SaveOffsets::healthCareLength &&
               hasCanonicalLayout(bytes) &&
               healthCarePrefixSize(bytes, Pc98SaveOffsets::healthCareLength).has_value();
    }
    try {
        std::vector<std::uint8_t> normalized;
        return isSourceLegacyHeader(bytes) &&
               normalizeSourceLegacySave(bytes, normalized).has_value();
    } catch (...) {
        return false;
    }
}

Pc98SaveData Pc98SaveFile::decode(std::span<const std::uint8_t> bytes) {
    Pc98SaveData result;
    std::optional<std::size_t> healthCareBytes;
    if (isSourceLegacyHeader(bytes)) {
        healthCareBytes = normalizeSourceLegacySave(bytes, result.raw);
    } else if (bytes.size() >= Pc98SaveOffsets::healthCareLength &&
               std::equal(magicText().begin(), magicText().end(), bytes.begin()) &&
               bytes[magicText().size()] == 0 && hasCanonicalLayout(bytes)) {
        healthCareBytes = healthCarePrefixSize(bytes, Pc98SaveOffsets::healthCareLength);
        if (healthCareBytes) result.raw.assign(bytes.begin(), bytes.end());
    }
    if (!healthCareBytes)
        throw Error("classic PM2 save: unsupported or malformed PARADISK stream");
    result.healthCareBytes = *healthCareBytes;
    if (result.raw.size() < Pc98SaveOffsets::serializedSize)
        result.raw.resize(Pc98SaveOffsets::serializedSize, 0);
    std::fill(result.raw.begin() + Pc98SaveOffsets::healthCare + *healthCareBytes,
              result.raw.begin() + Pc98SaveOffsets::serializedSize, 0);
    write16(result.raw, Pc98SaveOffsets::healthCareLength,
            static_cast<std::uint16_t>(Pc98SaveOffsets::healthCareSize));
    copyField(result.daughterName, result.raw, Pc98SaveOffsets::daughterName);
    copyField(result.familyName, result.raw, Pc98SaveOffsets::familyName);

    result.saveYear = read16(result.raw, Pc98SaveOffsets::saveYear);
    result.saveMonth = read16(result.raw, Pc98SaveOffsets::saveMonth);
    result.saveWeekday = read16(result.raw, Pc98SaveOffsets::saveWeekday);
    result.saveDay = read16(result.raw, Pc98SaveOffsets::saveDay);
    result.constitution = read16(result.raw, Pc98SaveOffsets::constitution);
    result.strength = read16(result.raw, Pc98SaveOffsets::strength);
    result.intelligence = read16(result.raw, Pc98SaveOffsets::intelligence);
    result.elegance = read16(result.raw, Pc98SaveOffsets::elegance);
    result.glamour = read16(result.raw, Pc98SaveOffsets::glamour);
    result.morality = read16(result.raw, Pc98SaveOffsets::morality);
    result.faith = read16(result.raw, Pc98SaveOffsets::faith);
    result.sin = read16(result.raw, Pc98SaveOffsets::sin);
    result.sensitivity = read16(result.raw, Pc98SaveOffsets::sensitivity);
    result.stress = read16(result.raw, Pc98SaveOffsets::stress);
    result.fighterReputation = read16(result.raw, Pc98SaveOffsets::fighterReputation);
    result.magicalReputation = read16(result.raw, Pc98SaveOffsets::magicalReputation);
    result.socialReputation = read16(result.raw, Pc98SaveOffsets::socialReputation);
    result.houseworkReputation = read16(result.raw, Pc98SaveOffsets::houseworkReputation);
    result.gold = read32(result.raw, Pc98SaveOffsets::gold);
    result.daughterAge = read16(result.raw, Pc98SaveOffsets::daughterAge);
    result.fatherAge = read16(result.raw, Pc98SaveOffsets::fatherAge);
    result.daughterBirthdayDay =
        read16(result.raw, Pc98SaveOffsets::daughterBirthdayDay);
    result.fatherBirthdayDay =
        read16(result.raw, Pc98SaveOffsets::fatherBirthdayDay);
    result.daughterBirthdayMonth =
        read16(result.raw, Pc98SaveOffsets::daughterBirthdayMonth);
    result.fatherBirthdayMonth =
        read16(result.raw, Pc98SaveOffsets::fatherBirthdayMonth);
    result.daughterBirthdayYear =
        read16(result.raw, Pc98SaveOffsets::daughterBirthdayYear);
    result.fatherBirthdayYear =
        read16(result.raw, Pc98SaveOffsets::fatherBirthdayYear);
    result.technicalValues = readCounters<Pc98SaveOffsets::technicalParameterCount>(
        result.raw, Pc98SaveOffsets::technicalParameters);
    result.technicalBaseValues =
        readCounters<Pc98SaveOffsets::technicalParameterCount>(
            result.raw, Pc98SaveOffsets::technicalBaseParameters);
    result.technicalPreviousValues =
        readCounters<Pc98SaveOffsets::technicalParameterCount>(
            result.raw, Pc98SaveOffsets::technicalPrevious);
    result.height = read16(result.raw, Pc98SaveOffsets::height);
    result.weight = read16(result.raw, Pc98SaveOffsets::weight);
    result.bust = read16(result.raw, Pc98SaveOffsets::bust);
    result.waist = read16(result.raw, Pc98SaveOffsets::waist);
    result.hips = read16(result.raw, Pc98SaveOffsets::hips);
    result.adventureMaxHp = read16(result.raw, Pc98SaveOffsets::adventureMaxHp);
    result.adventureMaxMp = read16(result.raw, Pc98SaveOffsets::adventureMaxMp);
    result.adventureHp = read16(result.raw, Pc98SaveOffsets::adventureHp);
    result.adventureMp = read16(result.raw, Pc98SaveOffsets::adventureMp);
    result.sickness = read16(result.raw, Pc98SaveOffsets::sickness);
    result.delinquency = read16(result.raw, Pc98SaveOffsets::delinquency);
    result.popularity = read16(result.raw, Pc98SaveOffsets::popularity);
    result.schoolCounters = readCounters<Pc98SaveOffsets::schoolCounterCount>(
        result.raw, Pc98SaveOffsets::schoolCounters);
    result.workCounters = readCounters<Pc98SaveOffsets::workCounterCount>(
        result.raw, Pc98SaveOffsets::workCounters);
    result.workAttemptCounters =
        readCounters<Pc98SaveOffsets::workAttemptCounterCount>(
            result.raw, Pc98SaveOffsets::workAttemptCounters);
    result.adventureTotal = read16(result.raw, Pc98SaveOffsets::adventureCounters);
    result.adventureEast = read16(result.raw, Pc98SaveOffsets::adventureCounters + 2U);
    result.freeTime = read16(result.raw, Pc98SaveOffsets::freeTimeCounters);
    result.freeTimeSecondary = read16(result.raw, Pc98SaveOffsets::freeTimeCounters + 2U);
    result.princeRelationship = read16(result.raw, Pc98SaveOffsets::princeRelationship);
    result.fatherRelationship = read16(result.raw, Pc98SaveOffsets::fatherRelationship);
    result.butlerRelationship = read16(result.raw, Pc98SaveOffsets::butlerRelationship);
    result.maternalInstinct = read16(result.raw, Pc98SaveOffsets::maternalInstinct);
    result.monstersKilled = read16(result.raw, Pc98SaveOffsets::monstersKilled);
    result.currentYear = read16(result.raw, Pc98SaveOffsets::currentYear);
    result.currentMonth = read16(result.raw, Pc98SaveOffsets::currentMonth);
    result.currentWeekday = read16(result.raw, Pc98SaveOffsets::currentWeekday);
    result.currentDay = read16(result.raw, Pc98SaveOffsets::currentDay);
    result.lastDayOfMonth = read16(result.raw, Pc98SaveOffsets::lastDayOfMonth);
    return result;
}

std::vector<std::uint8_t> Pc98SaveFile::encode(const Pc98SaveData& data) {
    auto bytes = data.raw;
    if (bytes.size() < Pc98SaveOffsets::serializedSize) {
        bytes.assign(Pc98SaveOffsets::serializedSize, 0);
    }
    const auto magic = magicText();
    std::copy(magic.begin(), magic.end(), bytes.begin() +
              static_cast<std::ptrdiff_t>(Pc98SaveOffsets::magic));
    bytes[Pc98SaveOffsets::magic + magic.size()] = 0;
    initializeCanonicalLayout(bytes);
    writeField(bytes, Pc98SaveOffsets::daughterName, data.daughterName);
    writeField(bytes, Pc98SaveOffsets::familyName, data.familyName);
    write16(bytes, Pc98SaveOffsets::saveYear, data.saveYear);
    write16(bytes, Pc98SaveOffsets::saveMonth, data.saveMonth);
    write16(bytes, Pc98SaveOffsets::saveWeekday, data.saveWeekday);
    write16(bytes, Pc98SaveOffsets::saveDay, data.saveDay);
    write16(bytes, Pc98SaveOffsets::constitution, data.constitution);
    write16(bytes, Pc98SaveOffsets::strength, data.strength);
    write16(bytes, Pc98SaveOffsets::intelligence, data.intelligence);
    write16(bytes, Pc98SaveOffsets::elegance, data.elegance);
    write16(bytes, Pc98SaveOffsets::glamour, data.glamour);
    write16(bytes, Pc98SaveOffsets::morality, data.morality);
    write16(bytes, Pc98SaveOffsets::faith, data.faith);
    write16(bytes, Pc98SaveOffsets::sin, data.sin);
    write16(bytes, Pc98SaveOffsets::sensitivity, data.sensitivity);
    write16(bytes, Pc98SaveOffsets::stress, data.stress);
    write16(bytes, Pc98SaveOffsets::fighterReputation, data.fighterReputation);
    write16(bytes, Pc98SaveOffsets::magicalReputation, data.magicalReputation);
    write16(bytes, Pc98SaveOffsets::socialReputation, data.socialReputation);
    write16(bytes, Pc98SaveOffsets::houseworkReputation, data.houseworkReputation);
    write32(bytes, Pc98SaveOffsets::gold, data.gold);
    write16(bytes, Pc98SaveOffsets::daughterAge, data.daughterAge);
    write16(bytes, Pc98SaveOffsets::fatherAge, data.fatherAge);
    write16(bytes, Pc98SaveOffsets::daughterBirthdayDay,
            data.daughterBirthdayDay);
    write16(bytes, Pc98SaveOffsets::fatherBirthdayDay, data.fatherBirthdayDay);
    write16(bytes, Pc98SaveOffsets::daughterBirthdayMonth,
            data.daughterBirthdayMonth);
    write16(bytes, Pc98SaveOffsets::fatherBirthdayMonth,
            data.fatherBirthdayMonth);
    write16(bytes, Pc98SaveOffsets::daughterBirthdayYear,
            data.daughterBirthdayYear);
    write16(bytes, Pc98SaveOffsets::fatherBirthdayYear,
            data.fatherBirthdayYear);
    writeCounters(bytes, Pc98SaveOffsets::technicalParameters,
                  data.technicalValues);
    writeCounters(bytes, Pc98SaveOffsets::technicalBaseParameters,
                  data.technicalBaseValues);
    writeCounters(bytes, Pc98SaveOffsets::technicalPrevious,
                  data.technicalPreviousValues);
    write16(bytes, Pc98SaveOffsets::height, data.height);
    write16(bytes, Pc98SaveOffsets::weight, data.weight);
    write16(bytes, Pc98SaveOffsets::bust, data.bust);
    write16(bytes, Pc98SaveOffsets::waist, data.waist);
    write16(bytes, Pc98SaveOffsets::hips, data.hips);
    write16(bytes, Pc98SaveOffsets::adventureMaxHp, data.adventureMaxHp);
    write16(bytes, Pc98SaveOffsets::adventureMaxMp, data.adventureMaxMp);
    write16(bytes, Pc98SaveOffsets::adventureHp, data.adventureHp);
    write16(bytes, Pc98SaveOffsets::adventureMp, data.adventureMp);
    write16(bytes, Pc98SaveOffsets::sickness, data.sickness);
    write16(bytes, Pc98SaveOffsets::delinquency, data.delinquency);
    write16(bytes, Pc98SaveOffsets::popularity, data.popularity);
    writeCounters(bytes, Pc98SaveOffsets::schoolCounters, data.schoolCounters);
    writeCounters(bytes, Pc98SaveOffsets::workCounters, data.workCounters);
    writeCounters(bytes, Pc98SaveOffsets::workAttemptCounters,
                  data.workAttemptCounters);
    write16(bytes, Pc98SaveOffsets::adventureCounters, data.adventureTotal);
    write16(bytes, Pc98SaveOffsets::adventureCounters + 2U, data.adventureEast);
    write16(bytes, Pc98SaveOffsets::freeTimeCounters, data.freeTime);
    write16(bytes, Pc98SaveOffsets::freeTimeCounters + 2U, data.freeTimeSecondary);
    write16(bytes, Pc98SaveOffsets::princeRelationship, data.princeRelationship);
    write16(bytes, Pc98SaveOffsets::fatherRelationship, data.fatherRelationship);
    write16(bytes, Pc98SaveOffsets::butlerRelationship, data.butlerRelationship);
    write16(bytes, Pc98SaveOffsets::maternalInstinct, data.maternalInstinct);
    write16(bytes, Pc98SaveOffsets::monstersKilled, data.monstersKilled);
    write16(bytes, Pc98SaveOffsets::currentYear, data.currentYear);
    write16(bytes, Pc98SaveOffsets::currentMonth, data.currentMonth);
    write16(bytes, Pc98SaveOffsets::currentWeekday, data.currentWeekday);
    write16(bytes, Pc98SaveOffsets::currentDay, data.currentDay);
    write16(bytes, Pc98SaveOffsets::lastDayOfMonth, data.lastDayOfMonth);
    // PARADISK.ASM ends the stream at 0x1b12, immediately after the 16-byte
    // health-care string.  There is no checksum field in this format.  If a
    // caller supplied a larger compatible container, its trailing extension
    // bytes remain untouched.
    return bytes;
}

Pc98SaveData Pc98SaveFile::read(const std::filesystem::path& path) {
    std::ifstream stream(path, std::ios::binary);
    if (!stream) {
        throw Error("classic PM2 save open failed: " + path.string());
    }
    std::vector<std::uint8_t> bytes((std::istreambuf_iterator<char>(stream)),
                                    std::istreambuf_iterator<char>());
    return decode(bytes);
}

Pc98SaveHeader Pc98SaveFile::readHeader(const std::filesystem::path& path) {
    std::ifstream stream(path, std::ios::binary);
    if (!stream) {
        throw Error("classic PM2 save open failed: " + path.string());
    }

    // DKLOAD clears the destination before DOS reads at most CX bytes. A short
    // read is still success, so HEADER_GET sees zeroes for missing bytes.
    std::array<std::uint8_t, sourceLoadBufferSize> memory{};
    stream.read(reinterpret_cast<char*>(memory.data()),
                static_cast<std::streamsize>(memory.size()));
    if (stream.bad()) {
        throw Error("classic PM2 save header read failed: " + path.string());
    }

    const auto bytes = std::span<const std::uint8_t>(memory);
    Pc98SaveHeader result;
    std::copy_n(memory.begin() + static_cast<std::ptrdiff_t>(
                    Pc98SaveOffsets::daughterName),
                result.daughterName.size(), result.daughterName.begin());
    std::copy_n(memory.begin() + static_cast<std::ptrdiff_t>(
                    Pc98SaveOffsets::familyName),
                result.familyName.size(), result.familyName.begin());
    result.saveYear = readSpan16(bytes, Pc98SaveOffsets::saveYear);
    result.saveMonth = readSpan16(bytes, Pc98SaveOffsets::saveMonth);
    result.saveWeekday = readSpan16(bytes, Pc98SaveOffsets::saveWeekday);
    result.saveDay = readSpan16(bytes, Pc98SaveOffsets::saveDay);
    return result;
}

void Pc98SaveFile::write(const std::filesystem::path& path, const Pc98SaveData& data) {
    const auto bytes = encode(data);
    // Stage the new contents in the same directory so a failed write leaves
    // the previous slot intact and the final rename stays on one filesystem.
    static std::atomic<unsigned long> sequence{0};
    const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
    std::filesystem::path staging;
    for (int attempt = 0; attempt < 16; ++attempt) {
        auto candidate = path;
        candidate += ".tmp-" + std::to_string(stamp) + "-" +
                     std::to_string(sequence.fetch_add(1, std::memory_order_relaxed));
        if (std::filesystem::create_directory(candidate)) {
            staging = std::move(candidate);
            break;
        }
    }
    if (staging.empty())
        throw Error("classic PM2 save staging failed: " + path.string());

    const auto stagedFile = staging / "save";
    try {
        std::ofstream stream(stagedFile, std::ios::binary);
        if (!stream)
            throw Error("classic PM2 save create failed: " + path.string());
        stream.write(reinterpret_cast<const char*>(bytes.data()),
                     static_cast<std::streamsize>(bytes.size()));
        stream.close();
        if (!stream)
            throw Error("classic PM2 save write failed: " + path.string());
        std::filesystem::rename(stagedFile, path);
    } catch (...) {
        std::error_code ignored;
        std::filesystem::remove(stagedFile, ignored);
        std::filesystem::remove(staging, ignored);
        throw;
    }
    std::error_code ignored;
    std::filesystem::remove(staging, ignored);
}

} // namespace pm2
