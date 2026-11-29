#pragma once

#include <array>
#include <cstdint>
#include <filesystem>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace pm2 {

// PARADISK.ASM's PM2/ver1.02 stream layout.  The decoder also accepts the
// source-supported v1.00/v1.01 streams and normalizes their shorter header.
// ValleyBell/PC98VNResearch's
// PM2_SaveFormat.txt and its 6930-byte PC-98-compatible sample independently
// confirm these offsets.  DISKSV writes SAVE_DATA_LENGTH (0x1b12), not an
// 8192-byte sector buffer, and this format contains no checksum word.
struct Pc98SaveOffsets {
    static constexpr std::size_t serializedSize = 0x1b12;
    // Retain the historical name for callers that allocate a canonical save.
    static constexpr std::size_t fileSize = serializedSize;
    static constexpr std::size_t magic = 0x0000;
    static constexpr std::size_t magicLength = 0x000c;
    static constexpr std::size_t headerProfileLength = 0x000c;
    static constexpr std::size_t daughterName = 0x000e;
    static constexpr std::size_t familyName = 0x0020;
    static constexpr std::size_t saveYear = 0x0032;
    static constexpr std::size_t saveMonth = 0x0034;
    static constexpr std::size_t saveWeekday = 0x0036;
    static constexpr std::size_t saveDay = 0x0038;
    static constexpr std::size_t constitution = 0x003e;
    static constexpr std::size_t strength = 0x0040;
    static constexpr std::size_t intelligence = 0x0042;
    static constexpr std::size_t elegance = 0x0044;
    static constexpr std::size_t glamour = 0x0046;
    static constexpr std::size_t morality = 0x0048;
    static constexpr std::size_t faith = 0x004a;
    static constexpr std::size_t sin = 0x004c;
    static constexpr std::size_t sensitivity = 0x004e;
    static constexpr std::size_t stress = 0x0050;
    static constexpr std::size_t fighterReputation = 0x0054;
    static constexpr std::size_t magicalReputation = 0x0056;
    static constexpr std::size_t socialReputation = 0x0058;
    static constexpr std::size_t houseworkReputation = 0x005a;
    static constexpr std::size_t combatSkill = 0x005c;
    static constexpr std::size_t combatAttack = 0x005e;
    static constexpr std::size_t combatDefense = 0x0060;
    static constexpr std::size_t magicalSkill = 0x0062;
    static constexpr std::size_t magicalAttack = 0x0064;
    static constexpr std::size_t magicalDefense = 0x0066;
    static constexpr std::size_t technicalParameters = 0x005c;
    static constexpr std::size_t technicalParameterCount = 12;
    static constexpr std::size_t technicalBaseParameters = 0x0076;
    static constexpr std::size_t technicalPrevious = 0x008e;
    static constexpr std::size_t gold = 0x00b0;
    static constexpr std::size_t daughterAge = 0x00ba;
    static constexpr std::size_t fatherAge = 0x00bc;
    static constexpr std::size_t daughterBirthdayDay = 0x00be;
    static constexpr std::size_t fatherBirthdayDay = 0x00c0;
    static constexpr std::size_t daughterBirthdayMonth = 0x00c2;
    static constexpr std::size_t fatherBirthdayMonth = 0x00c4;
    static constexpr std::size_t daughterBirthdayYear = 0x00c6;
    static constexpr std::size_t fatherBirthdayYear = 0x00c8;
    static constexpr std::size_t height = 0x00d2;
    static constexpr std::size_t weight = 0x00d4;
    static constexpr std::size_t bust = 0x00d6;
    static constexpr std::size_t waist = 0x00d8;
    static constexpr std::size_t hips = 0x00da;
    static constexpr std::size_t adventureMaxHp = 0x00de;
    static constexpr std::size_t adventureMaxMp = 0x00e0;
    static constexpr std::size_t adventureHp = 0x00e2;
    static constexpr std::size_t adventureMp = 0x00e4;
    static constexpr std::size_t sickness = 0x00ea;
    static constexpr std::size_t delinquency = 0x00ec;
    static constexpr std::size_t popularity = 0x00ee;
    static constexpr std::size_t schoolCounters = 0x0152;
    static constexpr std::size_t schoolCounterCount = 11;
    static constexpr std::size_t workCounters = 0x0168;
    static constexpr std::size_t workCounterCount = 15;
    static constexpr std::size_t workAttemptCounters = 0x018a;
    static constexpr std::size_t workAttemptCounterCount = 15;
    static constexpr std::size_t adventureCounters = 0x01c8;
    static constexpr std::size_t freeTimeCounters = 0x01d2;
    static constexpr std::size_t princeRelationship = 0x0260;
    static constexpr std::size_t fatherRelationship = 0x0262;
    static constexpr std::size_t butlerRelationship = 0x0264;
    static constexpr std::size_t maternalInstinct = 0x0266;
    static constexpr std::size_t monstersKilled = 0x0268;
    static constexpr std::size_t currentYear = 0x0394;
    static constexpr std::size_t currentMonth = 0x0396;
    static constexpr std::size_t currentWeekday = 0x0398;
    static constexpr std::size_t currentDay = 0x039a;
    static constexpr std::size_t lastDayOfMonth = 0x039e;

    // Source block framing and the variable-length/string area used by
    // Pc98ScriptSession's lossless retail VM bridge.
    static constexpr std::size_t parameterTableCount = 0x003a;
    static constexpr std::size_t baseBlockLength = 0x003c;
    static constexpr std::size_t technicalBlockLength = 0x0052;
    static constexpr std::size_t moneyBlockLength = 0x00ae;
    static constexpr std::size_t profileBlockLength = 0x00b4;
    static constexpr std::size_t battleBlockLength = 0x00dc;
    static constexpr std::size_t statusBlockLength = 0x00e8;
    static constexpr std::size_t counterBlockLength = 0x0116;
    static constexpr std::size_t counterBlock = 0x0118;
    static constexpr std::size_t hiddenBlockLength = 0x025a;
    static constexpr std::size_t hiddenBlock = 0x025c;
    static constexpr std::size_t eventBlockLength = 0x026a;
    static constexpr std::size_t eventBlock = 0x026c;
    static constexpr std::size_t calendarBlockLength = 0x0392;
    static constexpr std::size_t calendarBlock = 0x0394;
    static constexpr std::size_t liveDaughterName = 0x03b2;
    static constexpr std::size_t liveDaughterNameSecondary = 0x03d4;
    static constexpr std::size_t liveFamilyName = 0x03f6;
    static constexpr std::size_t liveFamilyNameSecondary = 0x0418;
    static constexpr std::size_t fixedNameLength = 32;
    static constexpr std::size_t roomPicture = 0x0438;
    static constexpr std::size_t dressNumber = 0x043a;
    static constexpr std::size_t dressRecord = 0x043c;
    static constexpr std::size_t equipmentRecord = 0x04a8;
    static constexpr std::size_t armsRecord = 0x0514;
    static constexpr std::size_t itemMaximum = 0x0580;
    static constexpr std::size_t itemDimension = 0x0582;
    static constexpr std::size_t itemRecords = 0x0584;
    static constexpr std::size_t itemRecordSize = 110;
    static constexpr std::size_t itemRecordCount = 50;
    static constexpr std::size_t itemNameLength = 16;
    static constexpr std::size_t itemProgramLength = 64;
    static constexpr std::size_t itemHelpLength = 18;
    static constexpr std::size_t healthCareLength = 0x1b00;
    static constexpr std::size_t healthCare = 0x1b02;
    static constexpr std::size_t healthCareSize = 16;
};

struct Pc98SaveData {
    // Raw bytes are retained so an import/export round trip does not destroy
    // unknown flags, strings, item slots, or version-specific fields.
    std::vector<std::uint8_t> raw;
    std::array<std::uint8_t, 0x12> daughterName{};
    std::array<std::uint8_t, 0x12> familyName{};

    std::uint16_t saveYear{};
    std::uint16_t saveMonth{};
    std::uint16_t saveWeekday{};
    std::uint16_t saveDay{};

    std::uint16_t constitution{};
    std::uint16_t strength{};
    std::uint16_t intelligence{};
    std::uint16_t elegance{};
    std::uint16_t glamour{};
    std::uint16_t morality{};
    std::uint16_t faith{};
    std::uint16_t sin{};
    std::uint16_t sensitivity{};
    std::uint16_t stress{};
    std::uint16_t fighterReputation{};
    std::uint16_t magicalReputation{};
    std::uint16_t socialReputation{};
    std::uint16_t houseworkReputation{};
    std::uint32_t gold{};
    std::uint16_t daughterAge{};
    std::uint16_t fatherAge{};
    std::uint16_t daughterBirthdayDay{};
    std::uint16_t fatherBirthdayDay{};
    std::uint16_t daughterBirthdayMonth{};
    std::uint16_t fatherBirthdayMonth{};
    std::uint16_t daughterBirthdayYear{};
    std::uint16_t fatherBirthdayYear{};

    // The classic file keeps a displayed/current technical block followed by
    // two repeated blocks.  Their exact historical labels vary by editor,
    // but preserving all three is necessary for a lossless field mapper and
    // gives the retail bridge usable current technical values.
    std::array<std::uint16_t, Pc98SaveOffsets::technicalParameterCount>
        technicalValues{};
    std::array<std::uint16_t, Pc98SaveOffsets::technicalParameterCount>
        technicalBaseValues{};
    std::array<std::uint16_t, Pc98SaveOffsets::technicalParameterCount>
        technicalPreviousValues{};

    std::uint16_t height{};
    std::uint16_t weight{};
    std::uint16_t bust{};
    std::uint16_t waist{};
    std::uint16_t hips{};
    std::uint16_t adventureMaxHp{};
    std::uint16_t adventureMaxMp{};
    std::uint16_t adventureHp{};
    std::uint16_t adventureMp{};
    std::uint16_t sickness{};
    std::uint16_t delinquency{};
    std::uint16_t popularity{};

    std::array<std::uint16_t, Pc98SaveOffsets::schoolCounterCount> schoolCounters{};
    std::array<std::uint16_t, Pc98SaveOffsets::workCounterCount> workCounters{};
    std::array<std::uint16_t, Pc98SaveOffsets::workAttemptCounterCount>
        workAttemptCounters{};
    std::uint16_t adventureTotal{};
    std::uint16_t adventureEast{};
    std::uint16_t freeTime{};
    std::uint16_t freeTimeSecondary{};
    std::uint16_t princeRelationship{};
    std::uint16_t fatherRelationship{};
    std::uint16_t butlerRelationship{};
    std::uint16_t maternalInstinct{};
    std::uint16_t monstersKilled{};
    std::uint16_t currentYear{};
    std::uint16_t currentMonth{};
    std::uint16_t currentWeekday{};
    std::uint16_t currentDay{};
    std::uint16_t lastDayOfMonth{};
    // Original prefix copied by LOD_STRING_CK. The canonical raw buffer is
    // padded for fixed-offset access even when the input omitted this field.
    std::size_t healthCareBytes{Pc98SaveOffsets::healthCareSize};
};

struct Pc98SaveHeader {
    std::array<std::uint8_t, 0x12> daughterName{};
    std::array<std::uint8_t, 0x12> familyName{};
    std::uint16_t saveYear{};
    std::uint16_t saveMonth{};
    std::uint16_t saveWeekday{};
    std::uint16_t saveDay{};
};

class Pc98SaveFile {
public:
    static constexpr std::size_t sourceLoadBufferSize = 7000;

    static constexpr std::string_view magicText() noexcept {
        return "PM2/ver1.02";
    }

    static bool isCompatible(std::span<const std::uint8_t> bytes) noexcept;
    static Pc98SaveData decode(std::span<const std::uint8_t> bytes);
    static std::vector<std::uint8_t> encode(const Pc98SaveData& data);

    static Pc98SaveData read(const std::filesystem::path& path);
    // PARADISK::PDISK_CHECK calls DKLOAD into a zeroed 7000-byte buffer, then
    // HEADER_GET reads fixed offsets without validating the version or length.
    static Pc98SaveHeader readHeader(const std::filesystem::path& path);
    static void write(const std::filesystem::path& path, const Pc98SaveData& data);
};

} // namespace pm2
