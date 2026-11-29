#include "pc98_script_session_shared.hpp"

// Original PARADISK/FFDISK classic save fields and slot paths.

namespace pm2 {
bool Pc98ScriptSession::applyClassicSaveFields(const Pc98SaveData& source) {
    try {
        // Encoding first also accepts a caller-created semantic fixture while
        // normalizing it to the exact PARADISK v1.02 framing.
        const auto normalizedSave = Pc98SaveFile::decode(Pc98SaveFile::encode(source));
        const auto bytes = std::span<const std::uint8_t>(normalizedSave.raw);
        const auto setBlock = [this, bytes](std::size_t offset, const auto& names) {
            for (std::size_t index = 0; index < names.size(); ++index) {
                runtime_.setVariable(std::string(names[index]),
                                     signedSaveWord(bytes, offset + index * 2U));
            }
        };

        setBlock(Pc98SaveOffsets::constitution, kSaveBaseNames);
        setBlock(Pc98SaveOffsets::fighterReputation, kSaveTechnicalNames);
        runtime_.setVariable("GOLD_GIRL",
                             static_cast<std::int32_t>(
                                 saveDword(bytes, Pc98SaveOffsets::gold)));
        setBlock(Pc98SaveOffsets::profileBlockLength + 2U, kSaveProfileNames);
        setBlock(Pc98SaveOffsets::adventureMaxHp, kSaveBattleNames);
        setBlock(Pc98SaveOffsets::sickness, kSaveStatusNames);

        auto offset = Pc98SaveOffsets::counterBlock;
        for (const auto& [group, count] : kSaveCounterGroups) {
            for (std::size_t index = 0; index < count; ++index) {
                runtime_.setVariable(indexedName(group, index),
                                     signedSaveWord(bytes, offset));
                offset += 2U;
            }
        }
        setBlock(Pc98SaveOffsets::hiddenBlock, kSaveHiddenNames);
        setBlock(Pc98SaveOffsets::eventBlock, kSaveEventNames);
        offset = Pc98SaveOffsets::eventBlock + kSaveEventNames.size() * 2U;
        for (std::size_t index = 0; index < 114U; ++index, offset += 2U) {
            runtime_.setVariable(indexedName("E_ETC", index),
                                 signedSaveWord(bytes, offset));
        }
        for (std::size_t index = 0; index < 14U; ++index, offset += 2U) {
            runtime_.setVariable(indexedName("FLG_TAKARA", index),
                                 signedSaveWord(bytes, offset));
        }
        setBlock(Pc98SaveOffsets::calendarBlock, kSaveCalendarNames);

        auto firstName = fixedSaveString(bytes, Pc98SaveOffsets::liveDaughterName,
                                         Pc98SaveOffsets::fixedNameLength);
        auto familyName = fixedSaveString(bytes, Pc98SaveOffsets::liveFamilyName,
                                          Pc98SaveOffsets::fixedNameLength);
        if (firstName.empty()) {
            firstName = fixedSaveString(bytes, Pc98SaveOffsets::daughterName,
                                        normalizedSave.daughterName.size());
        }
        if (familyName.empty()) {
            familyName = fixedSaveString(bytes, Pc98SaveOffsets::familyName,
                                         normalizedSave.familyName.size());
        }
        runtime_.setStringVariable("NAME_FIRST", std::move(firstName));
        runtime_.setStringVariable(
            "NAME_FIRST[1]",
            fixedSaveString(bytes, Pc98SaveOffsets::liveDaughterNameSecondary,
                            Pc98SaveOffsets::fixedNameLength));
        runtime_.setStringVariable("NAME_FAMILY", std::move(familyName));
        runtime_.setStringVariable(
            "NAME_FAMILY[1]",
            fixedSaveString(bytes, Pc98SaveOffsets::liveFamilyNameSecondary,
                            Pc98SaveOffsets::fixedNameLength));

        runtime_.setVariable("ROOM_PIC",
                             signedSaveWord(bytes, Pc98SaveOffsets::roomPicture));
        runtime_.setVariable("DRESS_NUM[0]",
                             signedSaveWord(bytes, Pc98SaveOffsets::dressNumber));
        const auto loadEquipment = [this, bytes](std::size_t record,
                                                  std::string_view prefix) {
            runtime_.setVariable(std::string(prefix) + "_ICON[0]",
                                 signedSaveWord(bytes, record));
            runtime_.setVariable(std::string(prefix) + "_GOLD[0]",
                                 signedSaveWord(bytes, record + 2U));
            runtime_.setStringVariable(
                std::string(prefix) + "_NAME[0]",
                fixedSaveString(bytes, record + 6U,
                                Pc98SaveOffsets::itemNameLength));
            runtime_.setStringVariable(
                std::string(prefix) + "_PROG[0]",
                fixedSaveString(bytes, record + 24U,
                                Pc98SaveOffsets::itemProgramLength));
            runtime_.setStringVariable(
                std::string(prefix) + "_HELP[0]",
                fixedSaveString(bytes, record + 90U,
                                Pc98SaveOffsets::itemHelpLength));
        };
        loadEquipment(Pc98SaveOffsets::dressRecord, "DRESS");
        loadEquipment(Pc98SaveOffsets::equipmentRecord, "EQUIP");
        loadEquipment(Pc98SaveOffsets::armsRecord, "ARMS");

        runtime_.setVariable("ITEM_MAX",
                             signedSaveWord(bytes, Pc98SaveOffsets::itemMaximum));
        runtime_.setVariable("ITEM_DIM",
                             static_cast<std::int32_t>(
                                 Pc98SaveOffsets::itemRecordCount));
        for (std::size_t index = 0; index < Pc98SaveOffsets::itemRecordCount;
             ++index) {
            const auto record = Pc98SaveOffsets::itemRecords +
                                index * Pc98SaveOffsets::itemRecordSize;
            runtime_.setVariable(indexedName("ITEM_ICON", index),
                                 signedSaveWord(bytes, record));
            runtime_.setVariable(indexedName("ITEM_GOLD", index),
                                 signedSaveWord(bytes, record + 2U));
            runtime_.setVariable(indexedName("ITEM_ATTR", index),
                                 signedSaveWord(bytes, record + 4U));
            runtime_.setStringVariable(
                indexedName("ITEM_NAME", index),
                fixedSaveString(bytes, record + 8U,
                                Pc98SaveOffsets::itemNameLength));
            runtime_.setStringVariable(
                indexedName("ITEM_PROG", index),
                fixedSaveString(bytes, record + 26U,
                                Pc98SaveOffsets::itemProgramLength));
            runtime_.setStringVariable(
                indexedName("ITEM_HELP", index),
                fixedSaveString(bytes, record + 92U,
                                Pc98SaveOffsets::itemHelpLength));
        }
        const auto healthCareBytes = std::min(source.healthCareBytes,
                                              Pc98SaveOffsets::healthCareSize);
        if (healthCareBytes != 0) {
            auto healthCare = runtime_.stringVariable("S_HEALTH_CARE");
            healthCare.resize(Pc98SaveOffsets::healthCareSize, '\0');
            std::copy_n(bytes.begin() + Pc98SaveOffsets::healthCare,
                        healthCareBytes, healthCare.begin());
            if (const auto end = healthCare.find('\0'); end != std::string::npos)
                healthCare.resize(end);
            runtime_.setStringVariable("S_HEALTH_CARE", std::move(healthCare));
        }
        classicSaveTemplate_ = std::move(normalizedSave);
        return true;
    } catch (const std::exception&) {
        return false;
    }
}

bool Pc98ScriptSession::exportClassicSave(Pc98SaveData& save) const {
    try {
        Pc98SaveData base;
        if (classicSaveTemplate_) {
            base = *classicSaveTemplate_;
        } else if (Pc98SaveFile::isCompatible(save.raw)) {
            base = Pc98SaveFile::decode(save.raw);
        } else {
            base = save;
        }
        auto bytes = Pc98SaveFile::encode(base);
        const auto value = [this](std::string_view name) {
            return runtime_.variable(std::string(name));
        };
        const auto setBlock = [&bytes, &value](std::size_t offset,
                                               const auto& names) {
            for (std::size_t index = 0; index < names.size(); ++index) {
                setSaveWord(bytes, offset + index * 2U, value(names[index]));
            }
        };

        const auto firstName = runtime_.stringVariable("NAME_FIRST");
        const auto familyName = runtime_.stringVariable("NAME_FAMILY");
        setFixedSaveString(bytes, Pc98SaveOffsets::daughterName,
                           base.daughterName.size(), firstName);
        setFixedSaveString(bytes, Pc98SaveOffsets::familyName,
                           base.familyName.size(), familyName);
        setSaveWord(bytes, Pc98SaveOffsets::saveYear, value("VAL_YEAR"));
        setSaveWord(bytes, Pc98SaveOffsets::saveMonth, value("VAL_MONTH"));
        setSaveWord(bytes, Pc98SaveOffsets::saveWeekday, value("VAL_WEEK"));
        setSaveWord(bytes, Pc98SaveOffsets::saveDay, value("VAL_DAY"));

        setBlock(Pc98SaveOffsets::constitution, kSaveBaseNames);
        setBlock(Pc98SaveOffsets::fighterReputation, kSaveTechnicalNames);
        setSaveDword(bytes, Pc98SaveOffsets::gold, value("GOLD_GIRL"));
        setBlock(Pc98SaveOffsets::profileBlockLength + 2U, kSaveProfileNames);
        setBlock(Pc98SaveOffsets::adventureMaxHp, kSaveBattleNames);
        setBlock(Pc98SaveOffsets::sickness, kSaveStatusNames);

        auto offset = Pc98SaveOffsets::counterBlock;
        for (const auto& [group, count] : kSaveCounterGroups) {
            for (std::size_t index = 0; index < count; ++index, offset += 2U) {
                setSaveWord(bytes, offset, value(indexedName(group, index)));
            }
        }
        setBlock(Pc98SaveOffsets::hiddenBlock, kSaveHiddenNames);
        setBlock(Pc98SaveOffsets::eventBlock, kSaveEventNames);
        offset = Pc98SaveOffsets::eventBlock + kSaveEventNames.size() * 2U;
        for (std::size_t index = 0; index < 114U; ++index, offset += 2U) {
            setSaveWord(bytes, offset, value(indexedName("E_ETC", index)));
        }
        for (std::size_t index = 0; index < 14U; ++index, offset += 2U) {
            setSaveWord(bytes, offset, value(indexedName("FLG_TAKARA", index)));
        }
        setBlock(Pc98SaveOffsets::calendarBlock, kSaveCalendarNames);

        setFixedSaveString(bytes, Pc98SaveOffsets::liveDaughterName,
                           Pc98SaveOffsets::fixedNameLength, firstName);
        setFixedSaveString(bytes, Pc98SaveOffsets::liveDaughterNameSecondary,
                           Pc98SaveOffsets::fixedNameLength,
                           runtime_.stringVariable("NAME_FIRST[1]"));
        setFixedSaveString(bytes, Pc98SaveOffsets::liveFamilyName,
                           Pc98SaveOffsets::fixedNameLength, familyName);
        setFixedSaveString(bytes, Pc98SaveOffsets::liveFamilyNameSecondary,
                           Pc98SaveOffsets::fixedNameLength,
                           runtime_.stringVariable("NAME_FAMILY[1]"));
        setSaveWord(bytes, Pc98SaveOffsets::roomPicture, value("ROOM_PIC"));
        setSaveWord(bytes, Pc98SaveOffsets::dressNumber, value("DRESS_NUM[0]"));

        const auto saveEquipment = [this, &bytes, &value](std::size_t record,
                                                           std::string_view prefix) {
            const auto key = [prefix](std::string_view suffix) {
                return std::string(prefix) + std::string(suffix) + "[0]";
            };
            setSaveWord(bytes, record, value(key("_ICON")));
            setSaveWord(bytes, record + 2U, value(key("_GOLD")));
            setFixedSaveString(bytes, record + 6U,
                               Pc98SaveOffsets::itemNameLength,
                               runtime_.stringVariable(key("_NAME")));
            setFixedSaveString(bytes, record + 24U,
                               Pc98SaveOffsets::itemProgramLength,
                               runtime_.stringVariable(key("_PROG")));
            setFixedSaveString(bytes, record + 90U,
                               Pc98SaveOffsets::itemHelpLength,
                               runtime_.stringVariable(key("_HELP")));
        };
        saveEquipment(Pc98SaveOffsets::dressRecord, "DRESS");
        saveEquipment(Pc98SaveOffsets::equipmentRecord, "EQUIP");
        saveEquipment(Pc98SaveOffsets::armsRecord, "ARMS");
        setSaveWord(bytes, Pc98SaveOffsets::itemMaximum, value("ITEM_MAX"));
        for (std::size_t index = 0; index < Pc98SaveOffsets::itemRecordCount;
             ++index) {
            const auto record = Pc98SaveOffsets::itemRecords +
                                index * Pc98SaveOffsets::itemRecordSize;
            setSaveWord(bytes, record, value(indexedName("ITEM_ICON", index)));
            setSaveWord(bytes, record + 2U, value(indexedName("ITEM_GOLD", index)));
            setSaveWord(bytes, record + 4U, value(indexedName("ITEM_ATTR", index)));
            setFixedSaveString(bytes, record + 8U,
                               Pc98SaveOffsets::itemNameLength,
                               runtime_.stringVariable(indexedName("ITEM_NAME", index)));
            setFixedSaveString(bytes, record + 26U,
                               Pc98SaveOffsets::itemProgramLength,
                               runtime_.stringVariable(indexedName("ITEM_PROG", index)));
            setFixedSaveString(bytes, record + 92U,
                               Pc98SaveOffsets::itemHelpLength,
                               runtime_.stringVariable(indexedName("ITEM_HELP", index)));
        }
        setFixedSaveString(bytes, Pc98SaveOffsets::healthCare,
                           Pc98SaveOffsets::healthCareSize,
                           runtime_.stringVariable("S_HEALTH_CARE"));
        save = Pc98SaveFile::decode(bytes);
        return true;
    } catch (const std::exception&) {
        return false;
    }
}

std::filesystem::path Pc98ScriptSession::classicSlotPath(
    std::int32_t slot) const {
    if (slot < 0 || slot > 99) {
        return {};
    }
    std::string filename = "F1";
    filename.push_back(static_cast<char>('0' + slot / 10));
    filename.push_back(static_cast<char>('0' + slot % 10));
    filename += ".GNX";
    return classicSaveDirectory_ / filename;
}

std::optional<std::filesystem::path>
Pc98ScriptSession::existingClassicSlotPath(std::int32_t slot) const {
    const auto expected = classicSlotPath(slot);
    if (expected.empty()) {
        return std::nullopt;
    }
    const auto isSlotFile = [](const std::filesystem::path& path) {
        std::error_code error;
        const auto status = std::filesystem::status(path, error);
        if (status.type() == std::filesystem::file_type::not_found &&
            error == std::errc::no_such_file_or_directory) {
            return false;
        }
        if (error)
            throw std::filesystem::filesystem_error("save slot status", path, error);
        if (!std::filesystem::exists(status)) return false;
        if (!std::filesystem::is_regular_file(status))
            throw Error("save slot is not a regular file: " + path.string());
        return true;
    };
    if (isSlotFile(expected)) return expected;

    const auto directory = classicSaveDirectory_.empty()
        ? std::filesystem::path(".") : classicSaveDirectory_;
    std::error_code error;
    const std::filesystem::directory_iterator first(directory, error);
    if (error == std::errc::no_such_file_or_directory) return std::nullopt;
    if (error)
        throw std::filesystem::filesystem_error("save directory scan", directory, error);

    const auto wanted = normalized(expected.filename().string());
    for (auto iterator = first; iterator != std::filesystem::directory_iterator{}; ++iterator) {
        const auto& path = iterator->path();
        if (normalized(path.filename().string()) == wanted && isSlotFile(path))
            return path;
    }
    return std::nullopt;
}


} // namespace pm2
