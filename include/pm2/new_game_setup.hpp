#pragma once

#include <optional>
#include <string>
#include <string_view>

namespace pm2 {

enum class NewGameSetupStage : int {
    Inactive = 0,
    FamilyName = 1,
    DaughterName = 2,
    DaughterBirthday = 3,
    GuardianAge = 4,
    GuardianBirthday = 5,
    BloodType = 6,
    Complete = 7,
};

// WIDNAME assigns resident palette 14 to the father and 15 to the daughter.
constexpr int pc98NameSetupPaletteRecord(NewGameSetupStage stage) noexcept {
    return stage == NewGameSetupStage::DaughterName ||
           stage == NewGameSetupStage::DaughterBirthday ||
           stage == NewGameSetupStage::BloodType ? 15 : 14;
}

struct NewGameSetupDate {
    int year{};
    int month{};
    int day{};
    bool operator==(const NewGameSetupDate&) const = default;
};

struct NewGameSetupState {
    NewGameSetupStage stage{NewGameSetupStage::Inactive};
    std::string familyName;
    std::string daughterName;
    std::string nameBuffer;
    // WIDNAME SCRN_MSG: 0 = stage default, 4/5 = rejected name prompt.
    int namePrompt{};
    int guardianAge{};
    bool guardianAgeHasInput{};
    int bloodType{};
    NewGameSetupDate daughterBirthday{};
    NewGameSetupDate guardianBirthday{};
    int calendarStartYear{1200};
    int calendarStartMonth{1};
};

enum class NewGameSetupTargetKind {
    NameButton,
    AgeDigit,
    AgeConfirm,
    Birthday,
    BloodType,
    Cancel,
};

struct NewGameSetupTarget {
    NewGameSetupTargetKind kind{NewGameSetupTargetKind::Cancel};
    int value{};
    NewGameSetupDate date{};
};

enum class NewGameSetupApplyResult {
    Ignored,
    Changed,
    Completed,
};

// Source coordinates use PC-98 graph byte-columns for X and scanlines for Y.
// The hit regions are transcribed from WIDNAME/WIDAGE/WIDBORTH/WIDBLOOD.
std::optional<NewGameSetupTarget> hitTestNewGameSetup(
    const NewGameSetupState& state, int mouseXBytes, int mouseY,
    bool cancelButton = false) noexcept;
NewGameSetupApplyResult applyNewGameSetupTarget(
    NewGameSetupState& state, const NewGameSetupTarget& target);

std::string_view newGameSetupNameButton(int button) noexcept;
int newGameSetupMonthDays(int year, int month) noexcept;
int newGameSetupWeekday(int year, int month, int day) noexcept;

} // namespace pm2
