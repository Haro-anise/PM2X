#include "pm2/new_game_setup.hpp"

#include "pm2/pc98_layout.hpp"

#include <array>
#include <cstdint>
#include <string>

namespace pm2 {
namespace {

constexpr int kNameFirstButton = 1;
constexpr int kNameLastCharacterButton = 60;
constexpr int kNameFinishButton = 61;
constexpr int kNameBackspaceButton = 62;
constexpr int kGuardianAgeMinimum = 10;
constexpr int kDaughterStartingYear = 1200;
constexpr int kDaughterStartingMonth = 1;

constexpr std::array<std::uint16_t, 60> kNameButtonCodes{
    0x8341, 0x8343, 0x8345, 0x8347, 0x8349, 0x834a, 0x834c, 0x834e,
    0x8350, 0x8352, 0x8354, 0x8356, 0x8358, 0x835a, 0x835c, 0x835e,
    0x8360, 0x8363, 0x8365, 0x8367, 0x8369, 0x836a, 0x836b, 0x836c,
    0x836d, 0x836e, 0x8371, 0x8374, 0x8377, 0x837a, 0x837d, 0x837e,
    0x8380, 0x8381, 0x8382, 0x8384, 0x8383, 0x8386, 0x8385, 0x8388,
    0x8389, 0x838a, 0x838b, 0x838c, 0x838d, 0x838f, 0x8393, 0x8387,
    0x814b, 0x814a, 0x8362, 0x819b, 0x815b, 0x8199, 0x8149, 0x8340,
    0x8342, 0x8344, 0x8346, 0x8348,
};
constexpr std::array<std::uint16_t, 21> kDakutenFrom{
    0x834a, 0x834c, 0x834e, 0x8350, 0x8352, 0x8354, 0x8356,
    0x8358, 0x835a, 0x835c, 0x835e, 0x8360, 0x8363, 0x8365,
    0x8367, 0x836e, 0x8371, 0x8374, 0x8377, 0x837a, 0x8345,
};
constexpr std::array<std::uint16_t, 21> kDakutenTo{
    0x834b, 0x834d, 0x834f, 0x8351, 0x8353, 0x8355, 0x8357,
    0x8359, 0x835b, 0x835d, 0x835f, 0x8361, 0x8364, 0x8366,
    0x8368, 0x836f, 0x8372, 0x8375, 0x8378, 0x837b, 0x8394,
};
constexpr std::array<std::uint16_t, 5> kHandakutenFrom{
    0x836e, 0x8371, 0x8374, 0x8377, 0x837a,
};
constexpr std::array<std::uint16_t, 5> kHandakutenTo{
    0x8370, 0x8373, 0x8376, 0x8379, 0x837c,
};
constexpr std::array<std::string_view, 2> kForbiddenNameBytes{
    std::string_view("\x81\x96\x81\x96\x81\x96", 6),
    std::string_view("\x81\x96\x81\x96\x81\x96\x81\x96", 8),
};

std::string_view codeBytes(std::uint16_t code) noexcept {
    static const auto bytes = [] {
        std::array<std::string, kNameButtonCodes.size()> result;
        for (std::size_t index = 0; index < kNameButtonCodes.size(); ++index) {
            result[index].push_back(static_cast<char>(kNameButtonCodes[index] >> 8U));
            result[index].push_back(static_cast<char>(kNameButtonCodes[index] & 0xffU));
        }
        return result;
    }();
    static const auto dakutenBytes = [] {
        std::array<std::string, kDakutenTo.size()> result;
        for (std::size_t index = 0; index < kDakutenTo.size(); ++index) {
            result[index].push_back(static_cast<char>(kDakutenTo[index] >> 8U));
            result[index].push_back(static_cast<char>(kDakutenTo[index] & 0xffU));
        }
        return result;
    }();
    static const auto handakutenBytes = [] {
        std::array<std::string, kHandakutenTo.size()> result;
        for (std::size_t index = 0; index < kHandakutenTo.size(); ++index) {
            result[index].push_back(static_cast<char>(kHandakutenTo[index] >> 8U));
            result[index].push_back(static_cast<char>(kHandakutenTo[index] & 0xffU));
        }
        return result;
    }();
    for (std::size_t index = 0; index < kNameButtonCodes.size(); ++index) {
        if (kNameButtonCodes[index] == code) return bytes[index];
    }
    for (std::size_t index = 0; index < kDakutenTo.size(); ++index) {
        if (kDakutenTo[index] == code) return dakutenBytes[index];
    }
    for (std::size_t index = 0; index < kHandakutenTo.size(); ++index) {
        if (kHandakutenTo[index] == code) return handakutenBytes[index];
    }
    return {};
}

std::uint16_t lastNameCode(std::string_view value) noexcept {
    if (value.size() < 2U) return 0;
    const auto first = static_cast<std::uint8_t>(value[value.size() - 2U]);
    const auto second = static_cast<std::uint8_t>(value[value.size() - 1U]);
    return static_cast<std::uint16_t>((static_cast<std::uint16_t>(first) << 8U) |
                                      second);
}

int daysInMonth(int year, int month) noexcept {
    constexpr std::array<int, 13> days{
        0, 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31,
    };
    if (month < 1 || month > 12) return 0;
    // KOSO4/WIDCLEND.ASM::MATSUJITSU -> URUU_CHK is intentionally not
    // Gregorian at century boundaries. The original checks (year - 1)
    // for the 100/400-year exceptions, then checks year for divisibility
    // by four. Preserve that observable PC-98 retail behavior: e.g.
    // 1201/02 has 29 displayed days while 1200/02 also has 29.
    // WEEK_CHK's *preceding-year* leap count uses the normal Gregorian
    // rule; only the current-year February/ordinal correction uses URUU_CHK.
    const int previousYear = year - 1;
    const bool sourceLeap = previousYear % 400 == 0 ||
        (previousYear % 100 != 0 && year % 4 == 0);
    if (month == 2 && year >= 1 && sourceLeap) return 29;
    return days[static_cast<std::size_t>(month)];
}

int weekday(int year, int month, int day) noexcept {
    constexpr std::array<int, 12> priorMonthDays{
        0, 31, 59, 90, 120, 151, 181, 212, 243, 273, 304, 334,
    };
    if (year < 1 || month < 1 || month > 12 || day < 1) return -1;
    const int previousYear = year - 1;
    const int leapDays = previousYear / 4 - previousYear / 100 +
                         previousYear / 400;
    int ordinal = priorMonthDays[static_cast<std::size_t>(month - 1)] + day;
    if (month > 2 && daysInMonth(year, 2) == 29) ++ordinal;
    return (leapDays + year - 1 + ordinal) % 7;
}

std::optional<NewGameSetupTarget> hitNameButton(int x, int y) noexcept {
    for (int button = Pc98EntryNameLayout::firstCharacterButton;
         button <= Pc98EntryNameLayout::backspaceButton; ++button) {
        const auto bounds = Pc98EntryNameLayout::hitButton(button);
        if (x >= bounds.xBytes && x < bounds.xBytes + bounds.widthBytes &&
            y >= bounds.yScanline &&
            y < bounds.yScanline + bounds.heightScanlines) {
            return NewGameSetupTarget{NewGameSetupTargetKind::NameButton,
                                      button, {}};
        }
    }
    return std::nullopt;
}

std::optional<NewGameSetupTarget> hitBirthday(
    const NewGameSetupState& state, int x, int y) noexcept {
    for (int monthOffset = 0;
         monthOffset < Pc98EntryBirthdayLayout::monthCount; ++monthOffset) {
        const auto panel = Pc98EntryBirthdayLayout::monthPanel(monthOffset);
        if (x < panel.xBytes ||
            x >= panel.xBytes + panel.widthBytes ||
            y < panel.yScanline ||
            y >= panel.yScanline + panel.heightScanlines) {
            continue;
        }
        const int absoluteMonth = state.calendarStartMonth - 1 + monthOffset;
        const int year = state.calendarStartYear + absoluteMonth / 12;
        const int month = absoluteMonth % 12 + 1;
        const int dayColumn =
            (x - panel.xBytes) /
            Pc98EntryBirthdayLayout::dayColumnStepBytes;
        const int dayRow =
            (y - panel.yScanline) /
            Pc98EntryBirthdayLayout::dayRowStepScanlines;
        if (dayColumn >= Pc98EntryBirthdayLayout::dayColumns ||
            dayRow >= Pc98EntryBirthdayLayout::dayRows) {
            return std::nullopt;
        }
        const int day = dayRow * Pc98EntryBirthdayLayout::dayColumns +
                        dayColumn + 1 - weekday(year, month, 1);
        if (day < 1 || day > daysInMonth(year, month)) {
            return std::nullopt;
        }
        return NewGameSetupTarget{NewGameSetupTargetKind::Birthday, 0,
                                  {year, month, day}};
    }
    return std::nullopt;
}

void appendNameCharacter(NewGameSetupState& state, std::uint16_t code) {
    const auto key = codeBytes(code);
    if (key.empty()) return;
    constexpr std::size_t nameCapacityBytes = 16;
    if (state.nameBuffer.size() + key.size() <= nameCapacityBytes) {
        state.nameBuffer.append(key);
    }
}

void applyNameButton(NewGameSetupState& state, int button) {

    if (button >= kNameFirstButton && button <= kNameLastCharacterButton) {
        const auto code = kNameButtonCodes[static_cast<std::size_t>(button - 1)];
        if (button == 49 || button == 50) {
            if (state.nameBuffer.size() < 2U) return;
            const bool handakuten = button == 49;
            const auto previous = lastNameCode(state.nameBuffer);
            if (handakuten) {
                for (std::size_t index = 0; index < kHandakutenFrom.size(); ++index) {
                    if (kHandakutenFrom[index] == previous) {
                        state.nameBuffer.resize(state.nameBuffer.size() - 2U);
                        appendNameCharacter(state, kHandakutenTo[index]);
                        return;
                    }
                }
            } else {
                for (std::size_t index = 0; index < kDakutenFrom.size(); ++index) {
                    if (kDakutenFrom[index] == previous) {
                        state.nameBuffer.resize(state.nameBuffer.size() - 2U);
                        appendNameCharacter(state, kDakutenTo[index]);
                        return;
                    }
                }
            }
            return;
        }
        appendNameCharacter(state, code);
        return;
    }

    if (button == kNameBackspaceButton) {
        if (state.nameBuffer.size() >= 2U) state.nameBuffer.resize(state.nameBuffer.size() - 2U);
        return;
    }
    if (button != kNameFinishButton) return;
    // WID_CHECK sets SCRN_MSG and branches back to WIDPNL_SELECT_RETRY,
    // which resets SSLINE_LEN even for a forbidden (non-empty) name.
    if (state.nameBuffer.empty()) {
        state.namePrompt = 4;
        return;
    }
    for (const auto forbidden : kForbiddenNameBytes) {
        if (state.nameBuffer == forbidden) {
            state.namePrompt = 5;
            state.nameBuffer.clear();
            return;
        }
    }
    state.namePrompt = 0;

    if (state.stage == NewGameSetupStage::FamilyName) {
        state.familyName = state.nameBuffer;
        state.nameBuffer.clear();
        state.stage = NewGameSetupStage::DaughterName;
    } else if (state.stage == NewGameSetupStage::DaughterName) {
        state.daughterName = state.nameBuffer;
        state.nameBuffer.clear();
        state.stage = NewGameSetupStage::DaughterBirthday;
        state.calendarStartYear = kDaughterStartingYear;
        state.calendarStartMonth = kDaughterStartingMonth;
    }
}

} // namespace

std::string_view newGameSetupNameButton(int button) noexcept {
    if (button < kNameFirstButton || button > kNameLastCharacterButton) return {};
    return codeBytes(kNameButtonCodes[static_cast<std::size_t>(button - 1)]);
}

int newGameSetupMonthDays(int year, int month) noexcept {
    return daysInMonth(year, month);
}

int newGameSetupWeekday(int year, int month, int day) noexcept {
    return weekday(year, month, day);
}

std::optional<NewGameSetupTarget> hitTestNewGameSetup(
    const NewGameSetupState& state, int mouseXBytes, int mouseY,
    bool cancelButton) noexcept {
    if (state.stage == NewGameSetupStage::Inactive ||
        state.stage == NewGameSetupStage::Complete) {
        return std::nullopt;
    }
    if (cancelButton) {
        return NewGameSetupTarget{NewGameSetupTargetKind::Cancel, 0, {}};
    }
    if (mouseXBytes < 0 || mouseY < 0) return std::nullopt;

    switch (state.stage) {
    case NewGameSetupStage::FamilyName:
    case NewGameSetupStage::DaughterName:
        return hitNameButton(mouseXBytes, mouseY);
    case NewGameSetupStage::DaughterBirthday:
    case NewGameSetupStage::GuardianBirthday:
        return hitBirthday(state, mouseXBytes, mouseY);
    case NewGameSetupStage::GuardianAge:
        for (int digit = 0; digit <= 9; ++digit) {
            const auto bounds = Pc98EntryAgeLayout::digit(digit);
            if (mouseXBytes >= bounds.xBytes &&
                mouseXBytes < bounds.xBytes + bounds.widthBytes &&
                mouseY >= bounds.yScanline &&
                mouseY < bounds.yScanline + bounds.heightScanlines) {
                return NewGameSetupTarget{NewGameSetupTargetKind::AgeDigit,
                                          digit, {}};
            }
        }
        {
            const auto bounds = Pc98EntryAgeLayout::confirm();
            if (mouseXBytes >= bounds.xBytes &&
                mouseXBytes < bounds.xBytes + bounds.widthBytes &&
                mouseY >= bounds.yScanline &&
                mouseY < bounds.yScanline + bounds.heightScanlines) {
                return NewGameSetupTarget{NewGameSetupTargetKind::AgeConfirm,
                                          0, {}};
            }
        }
        return std::nullopt;
    case NewGameSetupStage::BloodType: {
        for (int blood = 0;
             blood < Pc98EntryBloodTypeLayout::choiceCount; ++blood) {
            const auto bounds = Pc98EntryBloodTypeLayout::choice(blood);
            if (mouseXBytes >= bounds.xBytes &&
                mouseXBytes < bounds.xBytes + bounds.widthBytes &&
                mouseY >= bounds.yScanline &&
                mouseY < bounds.yScanline + bounds.heightScanlines) {
                return NewGameSetupTarget{NewGameSetupTargetKind::BloodType,
                                          blood, {}};
            }
        }
        return std::nullopt;
    }
    case NewGameSetupStage::Inactive:
    case NewGameSetupStage::Complete:
        return std::nullopt;
    }
    return std::nullopt;
}

NewGameSetupApplyResult applyNewGameSetupTarget(
    NewGameSetupState& state, const NewGameSetupTarget& target) {
    if (state.stage == NewGameSetupStage::Inactive ||
        state.stage == NewGameSetupStage::Complete) {
        return NewGameSetupApplyResult::Ignored;
    }

    if (target.kind == NewGameSetupTargetKind::Cancel) {
        switch (state.stage) {
        case NewGameSetupStage::FamilyName:
            state.nameBuffer.clear();
            return NewGameSetupApplyResult::Changed;
        case NewGameSetupStage::DaughterName:
            state.namePrompt = 0;
            state.nameBuffer.clear();
            state.stage = NewGameSetupStage::FamilyName;
            return NewGameSetupApplyResult::Changed;
        case NewGameSetupStage::DaughterBirthday:
            state.namePrompt = 0;
            state.daughterName.clear();
            state.nameBuffer.clear();
            state.stage = NewGameSetupStage::DaughterName;
            return NewGameSetupApplyResult::Changed;
        case NewGameSetupStage::GuardianAge:
            state.stage = NewGameSetupStage::DaughterBirthday;
            state.calendarStartYear = kDaughterStartingYear;
            state.calendarStartMonth = kDaughterStartingMonth;
            return NewGameSetupApplyResult::Changed;
        case NewGameSetupStage::GuardianBirthday:
            state.guardianAge = 0;
            state.guardianAgeHasInput = false;
            state.stage = NewGameSetupStage::GuardianAge;
            return NewGameSetupApplyResult::Changed;
        case NewGameSetupStage::BloodType:
            state.guardianBirthday = {};
            state.stage = NewGameSetupStage::GuardianBirthday;
            return NewGameSetupApplyResult::Changed;
        case NewGameSetupStage::Inactive:
        case NewGameSetupStage::Complete:
            return NewGameSetupApplyResult::Ignored;
        }
    }

    if (target.kind == NewGameSetupTargetKind::NameButton &&
        (state.stage == NewGameSetupStage::FamilyName ||
         state.stage == NewGameSetupStage::DaughterName) &&
        target.value >= kNameFirstButton &&
        target.value <= kNameBackspaceButton) {
        const auto before = state;
        applyNameButton(state, target.value);
        return before.nameBuffer != state.nameBuffer ||
                       before.namePrompt != state.namePrompt ||
                       before.familyName != state.familyName ||
                       before.daughterName != state.daughterName ||
                       before.stage != state.stage
                   ? NewGameSetupApplyResult::Changed
                   : NewGameSetupApplyResult::Ignored;
    }

    if (target.kind == NewGameSetupTargetKind::Birthday &&
        (state.stage == NewGameSetupStage::DaughterBirthday ||
         state.stage == NewGameSetupStage::GuardianBirthday) &&
        target.date.year > 0 && target.date.month >= 1 && target.date.month <= 12 &&
        target.date.day >= 1 && target.date.day <=
            daysInMonth(target.date.year, target.date.month) &&
        !(target.date.month == 2 && target.date.day == 29)) {
        if (state.stage == NewGameSetupStage::DaughterBirthday) {
            state.daughterBirthday = target.date;
            state.guardianAge = 0;
            state.guardianAgeHasInput = false;
            state.stage = NewGameSetupStage::GuardianAge;
        } else {
            state.guardianBirthday = target.date;
            if (state.guardianBirthday.month == state.daughterBirthday.month &&
                state.guardianBirthday.day < state.daughterBirthday.day) {
                ++state.guardianBirthday.year;
            }
            state.stage = NewGameSetupStage::BloodType;
        }
        return NewGameSetupApplyResult::Changed;
    }

    if (target.kind == NewGameSetupTargetKind::AgeDigit &&
        state.stage == NewGameSetupStage::GuardianAge &&
        target.value >= 0 && target.value <= 9) {
        state.guardianAge = (state.guardianAge % 10) * 10 + target.value;
        state.guardianAgeHasInput = true;
        return NewGameSetupApplyResult::Changed;
    }

    if (target.kind == NewGameSetupTargetKind::AgeConfirm &&
        state.stage == NewGameSetupStage::GuardianAge &&
        state.guardianAge >= kGuardianAgeMinimum &&
        state.daughterBirthday.year > 0 &&
        state.daughterBirthday.month >= 1 && state.daughterBirthday.month <= 12) {
        state.calendarStartYear = state.daughterBirthday.year -
                                  state.guardianAge + 10 - 1;
        state.calendarStartMonth = state.daughterBirthday.month;
        state.stage = NewGameSetupStage::GuardianBirthday;
        return NewGameSetupApplyResult::Changed;
    }

    if (target.kind == NewGameSetupTargetKind::BloodType &&
        state.stage == NewGameSetupStage::BloodType &&
        target.value >= 0 && target.value <= 3) {
        state.bloodType = target.value;
        state.stage = NewGameSetupStage::Complete;
        return NewGameSetupApplyResult::Completed;
    }

    return NewGameSetupApplyResult::Ignored;
}

} // namespace pm2
