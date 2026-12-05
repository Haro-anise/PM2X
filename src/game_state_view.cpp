#include "pm2/game_state_view.hpp"
#include "pm2/pc98_selector_options.hpp"

#include <algorithm>
#include <string_view>
#include <utility>

namespace pm2 {

std::uint64_t sourceHostTimerRemaining(const Pc98ScriptSession& session,
                                       const PM2GameStateView& view) {
    const auto& d = view.pendingReason;
    const auto kind = view.pendingHostWait;
    const char* counter = nullptr;
    if (kind == PendingHostWaitKind::Timer1) {
        const bool main = d == "PC-98 demo V-SYNC wait" ||
            d == "PC-98 text timer wait" || d == "PC-98 typewriter character wait" ||
            d == "EFC source timer wait" || d == "WWTOUR shock wait" ||
            d == "ENDING.COM frame pacing" || d == "OPENING.COM frame pacing" ||
            d == "ITEMSLCT demo V-SYNC wait" || d == "WIDMULT selection V-SYNC wait" ||
            d == "SLCT demo V-SYNC wait";
        counter = main ? "PM2_VSYNC_MAIN_REMAINING" : "PM2_TIMER1_REMAINING";
    } else if (kind == PendingHostWaitKind::Timer2) counter = "PM2_TIMER2_REMAINING";
    else if (kind == PendingHostWaitKind::Timer7) counter = "PM2_TIMER7_REMAINING";
    return counter ? static_cast<std::uint64_t>(std::max(0, session.runtime().variable(counter))) : 0;
}

PM2GameStateView make_game_state_view(const Pc98ScriptSession& session) {
    PM2GameStateView view;
    const auto core = session.snapshot();
    const auto& last = session.lastResult();

    view.currentProgram = session.currentProgram();
    view.scriptsLoaded = session.scriptsLoaded();
    view.totalSteps = session.totalSteps();
    view.stopReason = last.reason;
    view.pendingReason = last.detail;
    auto selectorX = core.numericVariables.find("WID1X");
    auto selectorY = core.numericVariables.find("WID1Y");
    if (selectorX == core.numericVariables.end())
        selectorX = core.numericVariables.find("PM2_SLCPOS_X");
    if (selectorY == core.numericVariables.end())
        selectorY = core.numericVariables.find("PM2_SLCPOS_Y");
    if (selectorX != core.numericVariables.end() &&
        selectorY != core.numericVariables.end()) {
        view.sourceSelectorOrigin = Pc98Anchor{
            selectorX->second, selectorY->second,
            Pc98CoordinateDomain::Selector};
    }
    if (last.nativeCall) {
        view.pendingSourceScript = last.nativeCall->location.script;
        view.pendingSourceLine = last.nativeCall->location.line;
    }
    if (last.nativeCall && last.nativeCall->abi.yield &&
        last.detail != "WIDDIRSL release wait") {
        view.pendingNative = last.nativeCall->name;
        const bool itemSelectorVsyncWait =
            (last.nativeCall->name == "ITEMSLCT" || last.nativeCall->name == "ITEMST") &&
            (last.detail == "ITEMSLCT demo V-SYNC wait" || last.detail == "WIDMULT selection V-SYNC wait");
        const bool dialogSelectorVsyncWait =
            (last.nativeCall->name == "SLCT" ||
             last.nativeCall->name == "SLCTX" ||
             last.nativeCall->name == "WWMUSYA") &&
            last.detail == "SLCT demo V-SYNC wait";
        if (last.nativeCall->name == "PARC" &&
            last.detail == "NAMEIN setup input") {
            view.pendingInput = PendingInputKind::NewGameSetup;
        } else if (last.nativeCall->name == "PARC" &&
            last.detail == "MAINLOOP command selection") {
            view.pendingInput = PendingInputKind::MainMenu;
        } else if (last.nativeCall->name == "PARC" &&
                   last.detail == "DSKTOOL slot selection") {
            view.pendingInput = PendingInputKind::SaveLoad;
        } else if ((last.nativeCall->name == "SLCT" ||
                    last.nativeCall->name == "SLCTX") &&
                   !dialogSelectorVsyncWait ||
                   (last.nativeCall->name == "ITEMSLCT" &&
                    !itemSelectorVsyncWait) ||
                   (last.nativeCall->name == "ITEMST" && !itemSelectorVsyncWait) ||
                   (last.nativeCall->name == "WWMUSYA" &&
                    last.detail == "WWMUSYA map selection")) {
            // WWMUSYA(15) uses the same canonical PM-BASIC selection queue as
            // SLCT/SLCTX. Keep one host choice owner rather than inventing a
            // second field-specific selector state.
            view.pendingInput = PendingInputKind::Dialog;
            if (last.nativeCall->name == "SLCT" ||
                last.nativeCall->name == "SLCTX" ||
                last.nativeCall->name == "WWMUSYA") {
                if (last.nativeCall->name == "WWMUSYA") {
                    const auto get = [&](const char* key, int fallback) {
                        const auto it = core.numericVariables.find(key);
                        return it == core.numericVariables.end() ? fallback : it->second;
                    };
                    view.sourceSelectorOrigin = Pc98Anchor{get("PM2_MUSHA_SELECTOR_X", 68),
                        get("PM2_MUSHA_SELECTOR_Y", 220), Pc98CoordinateDomain::Selector};
                }
                const auto address = static_cast<std::uint16_t>(last.nativeCall->abi.si);
                auto packed = readPc98SelectorPacked(session.runtime().guestMemory(),
                    address, last.nativeCall->name == "WWMUSYA");
                if (last.nativeCall->name == "SLCTX" && session.hasSourceCall("WIDONGEN"))
                    packed = startupAudioMenu(packed, session.sourceAudioCapabilities()).packed;
                view.pendingOptions = parsePc98SelectorOptions(packed);
                view.pendingOptionCount = static_cast<int>(view.pendingOptions.size());
            } else if (last.nativeCall->name == "ITEMSLCT" ||
                       last.nativeCall->name == "ITEMST") {
                view.pendingItemSelectorType = last.nativeCall->abi.ax;
                const auto count = core.numericVariables.find("ITEMID_CNT");
                const int optionCount = count == core.numericVariables.end()
                                            ? 0
                                            : std::clamp(count->second, 0, 256);
                view.pendingOptionCount = optionCount;
                view.pendingOptions.reserve(static_cast<std::size_t>(optionCount));
                view.pendingOptionGold.reserve(
                    static_cast<std::size_t>(optionCount));
                view.pendingOptionIconIds.reserve(
                    static_cast<std::size_t>(optionCount));
                view.pendingOptionExtra.reserve(
                    static_cast<std::size_t>(optionCount));
                view.pendingOptionParameters.reserve(
                    static_cast<std::size_t>(optionCount));
                for (int index = 0; index < optionCount; ++index) {
                    const auto name = core.stringVariables.find(
                        "ITEMID_TBL1[" + std::to_string(index) + "]");
                    view.pendingOptions.push_back(
                        name == core.stringVariables.end() ? std::string{} : name->second);
                    const auto price = core.numericVariables.find(
                        "ITEMID_TBL3[" + std::to_string(index) + "]");
                    view.pendingOptionGold.push_back(
                        price == core.numericVariables.end() ? 0 : price->second);
                    const auto icon = core.numericVariables.find(
                        "ITEMID_TBL2[" + std::to_string(index) + "]");
                    view.pendingOptionIconIds.push_back(
                        icon == core.numericVariables.end() ? 0 : icon->second);
                    const auto extra = core.stringVariables.find(
                        "ITEMID_TBL4[" + std::to_string(index) + "]");
                    view.pendingOptionExtra.push_back(
                        extra == core.stringVariables.end() ? std::string{}
                                                            : extra->second);
                    std::array<Pc98ItemParameterPresentation, 2> parameters{};
                    const auto firstLabel = core.stringVariables.find(
                        "ITEMID_TBL4[" + std::to_string(index) + "]");
                    if (firstLabel != core.stringVariables.end())
                        parameters[0].label = firstLabel->second;
                    const auto firstValue = core.numericVariables.find(
                        "ITEMID_TBL5[" + std::to_string(index) + "]");
                    if (firstValue != core.numericVariables.end())
                        parameters[0].value = firstValue->second;
                    const auto secondLabel = core.stringVariables.find(
                        "ITEMID_TBL6[" + std::to_string(index) + "]");
                    if (secondLabel != core.stringVariables.end())
                        parameters[1].label = secondLabel->second;
                    const auto secondValue = core.numericVariables.find(
                        "ITEMID_TBL7[" + std::to_string(index) + "]");
                    if (secondValue != core.numericVariables.end())
                        parameters[1].value = secondValue->second;
                    view.pendingOptionParameters.push_back(
                        std::move(parameters));
                }
            } else if (!last.nativeCall->abi.stringArguments.empty()) {
                const auto& options = last.nativeCall->abi.stringArguments.front();
                view.pendingOptionCount = options.empty()
                    ? 0
                    : static_cast<int>(std::count(options.begin(), options.end(), ',') + 1);
            }
        } else if (last.nativeCall->name == "WWMUSYA" &&
                   last.detail == "WWMUSYA field input") {
            view.pendingInput = PendingInputKind::MushaField;
        } else if ((last.nativeCall->name == "WAIT1" ||
                    last.nativeCall->name == "__PM2_TEXT_TIMER" ||
                    (last.nativeCall->name == "PARC" &&
                     (last.detail == "PC-98 timer/key poll" ||
                      last.detail == "ENDING.COM frame pacing" ||
                      last.detail == "OPENING.COM frame pacing")) ||
                    (last.nativeCall->name == "EFC" &&
                     last.detail == "EFC source timer wait") ||
                    (last.nativeCall->name == "PIC" &&
                     (last.detail == "PIC(13) OVLAP frame pacing" || last.detail == "PIC(1) pattern overlap pacing")) ||
                    ((last.nativeCall->name == "PTX" || last.nativeCall->name == "PTF") && last.detail == "PTMD overlap mask pacing") ||
                    ((last.nativeCall->name == "WWGIRL" || last.nativeCall->name == "PIC") &&
                     (last.detail == "WWGIRL smooth fade pacing" ||
                      last.detail == "WIDGIRL OVLAP frame pacing" ||
                      last.detail == "WWGIRL clear OVLAP frame pacing")) ||
                    (last.nativeCall->name == "WWTOUR" &&
                     last.detail == "WWTOUR shock wait") ||
                    (last.nativeCall->name == "TXPAUSE" &&
                     last.detail == "PC-98 demo V-SYNC wait") ||
                    ((last.nativeCall->name == "TXT" ||
                      last.nativeCall->name == "TXA" ||
                      last.nativeCall->name == "TXJP" ||
                      last.nativeCall->name == "TXPOINT" ||
                      last.nativeCall->name == "TXGOLD" ||
                      last.nativeCall->name == "TXS2KETA") &&
                     last.detail == "PC-98 typewriter character wait") ||
                    itemSelectorVsyncWait || dialogSelectorVsyncWait ||
                    (last.nativeCall->name == "EFC" &&
                     last.detail == "EFC source timer wait"))) {
            view.pendingHostWait = PendingHostWaitKind::Timer1;
            view.pendingWaitTicks = sourceHostTimerRemaining(session, view);
        } else if (last.nativeCall->name == "WAIT2") {
            view.pendingHostWait = PendingHostWaitKind::Timer2;
            const auto it = core.numericVariables.find("PM2_TIMER2_REMAINING");
            if (it != core.numericVariables.end() && it->second > 0) {
                view.pendingWaitTicks = static_cast<std::uint64_t>(it->second);
            }
        } else if ((last.nativeCall->name == "MUSIC" &&
                    last.detail == "MUSIC Timer7 wait") ||
                   (last.nativeCall->name == "WWANIME" &&
                    last.detail == "WWANIME Timer7 wait")) {
            view.pendingHostWait = PendingHostWaitKind::Timer7;
            const auto it = core.numericVariables.find("PM2_TIMER7_REMAINING");
            if (it != core.numericVariables.end() && it->second > 0) {
                view.pendingWaitTicks = static_cast<std::uint64_t>(it->second);
            }
        } else if (last.nativeCall->name == "WAITU" ||
                   last.nativeCall->name == "TXPAUSE" ||
                   (last.nativeCall->name == "PARC" &&
                    last.detail == "PC-98 mouse-button wait (PARC 10)")) {
            // EESTAF's PARC(10) is a user input wait, never an immediate
            // timer completion. Surface it through the host ACK channel.
            view.pendingHostWait = PendingHostWaitKind::UserAck;
        } else if ((last.nativeCall->name == "PTLD" ||
                    last.nativeCall->name == "PTLA") &&
                   last.detail == "WIDDISK MSWWAT button wait") {
            view.pendingHostWait = PendingHostWaitKind::UserAck;
        } else if ((last.nativeCall->name == "MUSWAT" ||
                    last.nativeCall->name == "TXF") &&
                   last.detail == "PC-98 stable button release polling") {
            view.pendingHostWait = PendingHostWaitKind::MouseButton;
            view.pendingWaitTicks = 1;
        }
    }

    if (view.pendingInput == PendingInputKind::NewGameSetup) {
        const auto numeric = [&core](const char* name) {
            const auto it = core.numericVariables.find(name);
            return it == core.numericVariables.end() ? 0 : it->second;
        };
        const auto string = [&core](const char* name) {
            const auto it = core.stringVariables.find(name);
            return it == core.stringVariables.end() ? std::string{} : it->second;
        };
        const int stage = numeric("PM2_NAMEIN_STAGE");
        if (stage >= static_cast<int>(NewGameSetupStage::FamilyName) &&
            stage <= static_cast<int>(NewGameSetupStage::Complete)) {
            view.newGameSetup.stage = static_cast<NewGameSetupStage>(stage);
        }
        view.newGameSetup.familyName = string("PM2_NAMEIN_FAMILY");
        view.newGameSetup.daughterName = string("PM2_NAMEIN_DAUGHTER");
        view.newGameSetup.nameBuffer = string("PM2_NAMEIN_BUFFER");
        view.newGameSetup.namePrompt = numeric("PM2_NAMEIN_PROMPT");
        view.newGameSetup.guardianAge = numeric("PM2_NAMEIN_AGE");
        view.newGameSetup.guardianAgeHasInput =
            numeric("PM2_NAMEIN_AGE_HAS_INPUT") != 0;
        view.newGameSetup.bloodType = numeric("PM2_NAMEIN_BLOOD");
        view.newGameSetup.daughterBirthday = {
            numeric("PM2_NAMEIN_GIRL_YEAR"),
            numeric("PM2_NAMEIN_GIRL_MONTH"),
            numeric("PM2_NAMEIN_GIRL_DAY"),
        };
        view.newGameSetup.guardianBirthday = {
            numeric("PM2_NAMEIN_GUARDIAN_YEAR"),
            numeric("PM2_NAMEIN_GUARDIAN_MONTH"),
            numeric("PM2_NAMEIN_GUARDIAN_DAY"),
        };
        view.newGameSetup.calendarStartYear = numeric("PM2_NAMEIN_START_YEAR");
        view.newGameSetup.calendarStartMonth = numeric("PM2_NAMEIN_START_MONTH");
    }

    // Read-only host startup role. The original START calls these three
    // subroutines (START.TXT:54-58), regardless of line layout or locale.
    if (view.pendingNative == "SLCTX" && view.pendingInput == PendingInputKind::Dialog) {
        if (session.hasSourceCall("WIDONGEN"))
            view.startupSelector = Pc98StartupSelectorKind::Audio;
        else if (session.hasSourceCall("WIDGAMEN"))
            view.startupSelector = Pc98StartupSelectorKind::Display;
        else if (session.hasSourceCall("WIDEMS"))
            view.startupSelector = Pc98StartupSelectorKind::Memory;
        // The explicit New/Load convenience API targets the documented
        // PARAINIT entry protocol only (FLG_START_MODE=1, lines 24-32).
        // Death/ending restart is not the initial title; never auto-answer it.
        view.initialTitleSelector = session.runtime().hasSourceLocal("FLG_START_MODE") &&
            session.runtime().variable("FLG_START_MODE") == 1;
    }
    view.daughterName = core.daughterName;
    view.familyName = core.familyName;
    view.year = core.year;
    view.month = core.month;
    view.day = core.day;
    view.weekday = core.weekday;
    view.age = core.age;
    view.gold = core.gold;
    view.stature = core.stature;
    view.weight = core.weight;
    view.bust = core.bust;
    view.waist = core.waist;
    view.hip = core.hip;
    view.bloodType = core.bloodType;
    view.baseParameters = core.baseParameters;
    view.stress = core.stress;
    view.illness = core.illness;
    view.runaway = core.runaway;
    view.romance = core.romance;
    const auto profileNumber = [&](std::string_view name) -> int {
        auto it = core.numericVariables.find(std::string(name));
        return it == core.numericVariables.end() ? 0 : it->second;
    };
    view.profileEquipmentIcon = profileNumber("EQUIP_ICON");
    view.profileWeaponIcon = profileNumber("ARMS_ICON");
    if (auto it = core.numericVariables.find("ROOM_PIC");
        it != core.numericVariables.end() && it->second >= 0 &&
        it->second < 6)
        view.roomPictureIndex = it->second;
    if (auto it = core.numericVariables.find("P_SYUGOSEI");
        it != core.numericVariables.end())
        view.profileGuardianStar = it->second;
    if (auto it = core.stringVariables.find("S_HEALTH_CARE");
        it != core.stringVariables.end())
        view.profileHealthText = it->second;
    view.scheduleSections = core.scheduleSections;
    view.scheduleWorks = core.scheduleWorks;
    view.scheduleCount = core.scheduleCount;
    view.scheduleNow = core.scheduleNow;
    view.currentSection = core.currentSection;
    view.currentWork = core.currentWork;
    view.schedule = core.schedule;
    view.currentTextWindow = core.text.currentWindow;
    view.text = core.text;
    view.lastText = core.text.lastText;
    const char* selectionName =
        (view.pendingNative == "ITEMSLCT" || view.pendingNative == "ITEMST")
            ? "ISITM" : "ISLCT";
    if (const auto it = core.numericVariables.find(selectionName);
        it != core.numericVariables.end()) {
        view.pendingSelection = it->second;
    }
    view.backgroundResource = core.background.resource;
    view.faceResource = core.face.resource;
    view.background = core.background;
    view.video = core.video;
    view.face = core.face;
    view.girl = core.girl;
    view.event = core.event;
    view.anime = core.anime;
    view.effect = core.effect;
    view.audio = core.audio;
    view.disk = core.disk;
    view.item = core.item;
    view.tournament = core.tournament;
    view.tournamentElementAttributes = core.tournamentElementAttributes;
    view.tournamentSourceRasterized = core.tournamentSourceRasterized;
    view.palette = core.palette;
    const auto displayMode = core.numericVariables.find("PM2_P98F_DISPLAY_MODE");
    if (displayMode != core.numericVariables.end())
        view.pc98DisplayMode = displayMode->second;
    view.musha = make_musha_presentation_state(session.mushaRuntime());
    const auto numeric = [&core](const char* name) {
        const auto it = core.numericVariables.find(name);
        return it == core.numericVariables.end() ? 0 : it->second;
    };
    view.sourceSelectorTextRasterized =
        numeric("PM2_SLCT_TEXT_RASTERIZED") != 0;
    view.sourceSelectorFocusLive = view.sourceSelectorTextRasterized &&
        numeric("PM2_SLCT_FRAME_ACTIVE") != 0 &&
        numeric("PM2_SLCT_FOCUS_LIVE") != 0;
    if (view.sourceSelectorFocusLive)
        view.sourceSelectorFocusedOption = numeric("PM2_SLCT_FOCUS");
    // START.WIDGAMEN has its own first row (color). ISLCT still holds
    // WIDONGEN's MT-32/GM index until the display selector returns.
    if (view.startupSelector == Pc98StartupSelectorKind::Display)
        view.pendingSelection = view.sourceSelectorFocusLive &&
            view.sourceSelectorFocusedOption >= 0
            ? view.sourceSelectorFocusedOption : 0;
    view.sourceDiskErrorWindowOpen =
        (view.pendingNative == "PTLD" || view.pendingNative == "PTLA") &&
        view.pendingHostWait == PendingHostWaitKind::UserAck &&
        numeric("PM2_MSWWAT_DISK_ERROR_PENDING") != 0;
    const auto diskErrorFilename =
        core.stringVariables.find("PM2_DSKWID_ERR_FILENAME");
    if (diskErrorFilename != core.stringVariables.end())
        view.sourceDiskErrorFilename = diskErrorFilename->second;
    view.graph = core.graph;
    view.command = core.command;
    if (view.pendingInput == PendingInputKind::MainMenu) view.command.active = true;
    view.fallbackNativeCalls = core.fallbackNativeCalls;
    return view;
}

std::string toString(PendingInputKind kind) {
    switch (kind) {
    case PendingInputKind::None: return "none";
    case PendingInputKind::MainMenu: return "main-menu";
    case PendingInputKind::Dialog: return "dialog";
    case PendingInputKind::SaveLoad: return "save-load";
    case PendingInputKind::MushaField: return "musha-field";
    case PendingInputKind::NewGameSetup: return "new-game-setup";
    }
    return "unknown";
}

std::string toString(PendingHostWaitKind kind) {
    switch (kind) {
    case PendingHostWaitKind::None: return "none";
    case PendingHostWaitKind::Timer1: return "timer1";
    case PendingHostWaitKind::Timer2: return "timer2";
    case PendingHostWaitKind::Timer7: return "timer7";
    case PendingHostWaitKind::UserAck: return "user-ack";
    case PendingHostWaitKind::MouseButton: return "mouse-button";
    }
    return "unknown";
}

} // namespace pm2
