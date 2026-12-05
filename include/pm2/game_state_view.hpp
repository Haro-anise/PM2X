#pragma once

#include "pm2/pc98_script_session.hpp"
#include "pm2/pc98_layout.hpp"
#include "pm2/musha_presentation.hpp"
#include "pm2/new_game_setup.hpp"

#include <array>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace pm2 {

enum class PendingInputKind {
    None,
    MainMenu,
    Dialog,
    SaveLoad,
    MushaField,
    NewGameSetup,
};

enum class Pc98StartupSelectorKind { None, Audio, Display, Memory };

enum class PendingHostWaitKind {
    None,
    Timer1,
    Timer2,
    Timer7,
    UserAck,
    MouseButton,
};

struct Pc98ItemParameterPresentation {
    std::string label;
    int value{};
};

struct PM2GameStateView {
    std::string currentProgram;
    std::size_t scriptsLoaded{};
    std::size_t totalSteps{};
    RuntimeResult::StopReason stopReason{RuntimeResult::StopReason::EndOfScript};
    PendingInputKind pendingInput{PendingInputKind::None};
    std::string pendingReason;
    std::string pendingNative;
    std::string pendingSourceScript;
    std::optional<Pc98Anchor> sourceSelectorOrigin;
    int pendingOptionCount{};
    std::vector<std::string> pendingOptions;
    bool sourceSelectorTextRasterized{};
    bool sourceSelectorFocusLive{};
    int sourceSelectorFocusedOption{-1};
    std::vector<int> pendingOptionGold;
    int pendingSelection{};
    PendingHostWaitKind pendingHostWait{PendingHostWaitKind::None};
    std::uint64_t pendingWaitTicks{};

    std::string daughterName;
    std::string familyName;
    int year{};
    int month{};
    int day{};
    int weekday{};
    int age{};
    int gold{};
    int stature{};
    int weight{};
    int bust{};
    int waist{};
    int hip{};
    int bloodType{};
    std::array<int, 9> baseParameters{};
    int stress{};
    bool illness{};
    bool runaway{};
    bool romance{};

    std::array<int, 5> scheduleSections{};
    std::array<int, 5> scheduleWorks{};
    int scheduleCount{};
    int scheduleNow{};
    int currentSection{};
    int currentWork{};
    RetailSchedulePresentationState schedule;

    int currentTextWindow{};
    std::string lastText;
    RetailTextState text;
    std::string backgroundResource;
    std::string faceResource;
    RetailBackgroundState background;
    Pc98VideoSnapshot video;
    RetailFaceState face;
    RetailGirlState girl;
    RetailEventState event;
    RetailAnimeState anime;
    RetailEffectState effect;
    RetailAudioState audio;
    RetailDiskState disk;
    RetailItemPresentationState item;
    RetailTournamentState tournament;
    RetailPaletteState palette;
    MushaPresentationState musha;
    RetailGraphPresentationState graph;
    RetailCommandPresentationState command;
    std::map<std::string, std::size_t> fallbackNativeCalls;

    // Source WIDMULT selector detail is appended to preserve the offsets of
    // the established read-only presentation snapshot fields above.
    std::vector<int> pendingOptionIconIds;
    std::vector<std::string> pendingOptionExtra;
    std::vector<std::array<Pc98ItemParameterPresentation, 2>>
        pendingOptionParameters;
    int pendingItemSelectorType{};
    // Source WIDTOUR element flags for the read-only tournament bracket.
    std::array<std::array<std::uint8_t, 16>, 4> tournamentElementAttributes{};
    bool tournamentSourceRasterized{};
    NewGameSetupState newGameSetup;
    // Appended so the established cross-mode presentation snapshot keeps its
    // earlier field offsets. PICTUER/WIDPROF own these read-only roles.
    int profileEquipmentIcon{};
    int profileWeaponIcon{};
    int profileGuardianStar{-1};
    std::string profileHealthText;
    // PC-98 ROOM_PIC selects the live MainRoom wall picture P001..P006.
    int roomPictureIndex{-1};
    // Native source line of the currently yielded selector, for distinguishing
    // PC-98 START.TXT audio/display/EMS prompts without presentation guesses.
    std::size_t pendingSourceLine{};
    Pc98StartupSelectorKind startupSelector{Pc98StartupSelectorKind::None};
    bool initialTitleSelector{};
    // V98SETCLR's live SW_ANALOG display mode, projected from P98F(3) even
    // while the NAMEIN C++ subprogram is using a resident palette record.
    int pc98DisplayMode{};
    // Source DSKWID_ERR_MSG's transient PT1 read-error window; this is
    // independent of the WIDDATSL save/load disk modal.
    bool sourceDiskErrorWindowOpen{};
    std::string sourceDiskErrorFilename;
};

PM2GameStateView make_game_state_view(const Pc98ScriptSession& session);
std::uint64_t sourceHostTimerRemaining(const Pc98ScriptSession& session,
                                       const PM2GameStateView& view);
std::string toString(PendingInputKind kind);
std::string toString(PendingHostWaitKind kind);

} // namespace pm2
