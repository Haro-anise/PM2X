#include "pc98_script_session_shared.hpp"
#include "pm2/pc98_video_wid.hpp"

// Session orchestration and PM-BASIC execution. See README_PC98_SESSION_MODULE_SPLIT_R14_20261123.md.

namespace pm2 {
std::string toString(ScriptTextEventKind kind) {
    switch (kind) {
    case ScriptTextEventKind::WindowOpen: return "window-open";
    case ScriptTextEventKind::WindowClose: return "window-close";
    case ScriptTextEventKind::WindowLine: return "window-text";
    case ScriptTextEventKind::WindowClear: return "window-clear";
    case ScriptTextEventKind::Pause: return "pause";
    case ScriptTextEventKind::VisualText: return "visual-text";
    case ScriptTextEventKind::GuardianStarIcon: return "guardian-star-icon";
    }
    return "window-text";
}

std::string daughterFaceResourceName(std::int32_t expression, std::int32_t age) {
    if (expression < 0 || expression > 18) {
        throw Error("TXGIRL expression is outside 0..18");
    }
    if (age < 10 || age > 18) {
        throw Error("TXGIRL daughter age is outside 10..18: " +
                    std::to_string(age));
    }
    const auto* family = age <= 13 ? "FACE10" : "FACE14";
    return std::string(family) + static_cast<char>('A' + expression) + ".PT1";
}

void Pc98ScriptSession::setPc98GlyphAtlas(const Pc98GlyphAtlas* atlas) {
    pc98GlyphAtlas_ = atlas != nullptr
        ? std::make_shared<const Pc98GlyphAtlas>(*atlas) : nullptr;
}

void Pc98ScriptSession::setPc98VisualCatalog(
    const Pc98VisualCatalog* catalog) {
    pc98VisualCatalog_ = catalog != nullptr
        ? std::make_shared<const Pc98VisualCatalog>(*catalog) : nullptr;
}

Pc98ScriptSession::Pc98ScriptSession(const ScriptProvider& provider)
    : provider_(provider), wwMushaAdapter_(provider.resources(), mushaRuntime_),
      runtime_(&nativeApi_), classicSaveDirectory_(provider.resources().root()) {
    // Pc98ScriptSession is also used directly by the full-raster gameplay
    // runner, bypassing RetailSession. The original WIDTEXT.ASM TXOPEN(16..18)
    // draws its SSTEXT2.PT1 mask/frame before dialogue; without this catalog
    // the same retail script produced bare dialogue on the harvest backdrop.
    // Install the real asset once here. RetailSession can later supply its
    // complete catalog using setPc98VisualCatalog() as before.
    if (provider_.resources().has("SSTEXT2.PT1")) {
        auto catalog = std::make_shared<Pc98VisualCatalog>();
        catalog->loadItemIcons(provider_.resources());
        catalog->loadHudPatterns(provider_.resources());
        catalog->loadNewGameFrames(provider_.resources());
        catalog->loadMainCommandPattern(provider_.resources());
        catalog->loadSpecialTextFramePatterns(provider_.resources());
        catalog->loadFrameCornerPatterns(provider_.resources());
        pc98VisualCatalog_ = std::move(catalog);
    }
    registerNatives();
    nativeApi_.setInvocationObserver(
        [](std::string_view name) {
            return isPc98GraphicsNativeName(name) ||
                   isWaitFenceNativeName(name);
        },
        [this](std::string_view name, const PmBasicAbiState& before,
               const PmBasicAbiState& after, bool handlerResolved) {
            observeNativeInvocation(name, before, after, handlerResolved);
        });
}

void Pc98ScriptSession::observeNativeInvocation(
    std::string_view name, const PmBasicAbiState& before,
    const PmBasicAbiState& after, bool handlerResolved) noexcept {
    try {
        if (after.yield) graphicsRecorder_.noteWaitFence();
        if (!isPc98GraphicsNativeName(name)) return;

        Pc98GraphicsCommandDraft command;
        command.operation = std::string(name);
        command.sourceScript = before.sourceScript;
        command.sourceLine = before.sourceLine;
        command.sourceColumn = before.sourceColumn;
        command.inputRegisters = before.registers();
        command.resultRegisters = after.registers();
        command.resolvedStringArguments = before.stringArguments;
        command.argumentExpressions = before.argumentExpressions;
        command.nativeResolved = handlerResolved;
        command.yielded = after.yield;
        command.repeatOnYield = after.repeatOnYield;
        command.yieldReason = after.yieldReason;
        if (isPatternSurfaceNativeName(name)) {
            command.logicalPage = patternDrawTarget_;
        }
        if (isPatternBankNativeName(name)) {
            command.bank = selectedPatternBank_;
            const auto* bank = findPatternBank(selectedPatternBank_);
            command.bankGeneration = bank == nullptr ? 0U : bank->generation;
        }
        (void)graphicsRecorder_.record(std::move(command));
    } catch (...) {
        // Shadow capture is observational: allocation or diagnostic failures
        // must never escape into the PM-BASIC native result/yield path.
    }
}

void Pc98ScriptSession::enableDeveloperShops() {
    setDeveloperShopsEnabled(true);
}

void Pc98ScriptSession::setDeveloperShopsEnabled(bool enabled) {
    if (developerShopsEnabled_ == enabled) return;
    developerShopsEnabled_ = enabled;
    if (enabled) {
        developerShopsOwnsLatch_ = runtime_.variable("IDBG[5]") == 0;
        if (developerShopsOwnsLatch_) runtime_.setVariable("IDBG[5]", 1);
    } else {
        if (developerShopsOwnsLatch_ && runtime_.variable("IDBG[5]") == 1)
            runtime_.setVariable("IDBG[5]", 0);
        developerShopsOwnsLatch_ = false;
    }
}

void Pc98ScriptSession::start(std::string entry) {
    guestBuffers_.clear();
    lastAsmBufferDump_.clear();
    latestScriptTextBufferBytes_.clear();
    childRuntime_.reset();
    runtime_.resetState();
    developerShopsOwnsLatch_ = developerShopsEnabled_;
    if (developerShopsEnabled_) runtime_.setVariable("IDBG[5]", 1);

    // Retail KS2TBL.ASM initializes FLAGEXIT DW 0.  BBC_END later sets it;
    // BBLOOP's first post-line branch tests that resident word.
    if (provider_.platform() == ScriptPlatform::Pc98Japanese) {
        runtime_.setVariable("FLAGEXIT", 0);
    }
    // The original parent DATA owns TEXTBUF for the life of the process. Give
    // the emulated region a zero WORD at VISUALTXTSTARTOFS before any child
    // call, then let BBTX2INI reset it again at the source editor boundary.
    guestBuffers_.resetVisualText();
    runtime_.setStringVariable("PM2_PARC_MAPPED_VISUAL_TEXT", {});
    runtime_.setVariable("PM2_PARC_VISUAL_BUFFER_LENGTH", 0);
    // PARAMETR.ASM defines this resident word as 50 before any PM-BASIC
    // script runs. A new game does not assign ITEM_DIM itself; leaving it at
    // the VM's zero default makes every shop report a full inventory.
    runtime_.setVariable("ITEM_DIM",
                         static_cast<std::int32_t>(Pc98SaveOffsets::itemRecordCount));
    // KOSO4/WIDSLCT.ASM WIDSLC_INIT initializes the resident origin once.
    runtime_.setVariable("WID1X", kPc98InitialDialogSelector.x);
    runtime_.setVariable("WID1Y", kPc98InitialDialogSelector.y);
    mushaRuntime_.leave();
    pendingMushaDirectionInput_.reset();
    initializeTextPresentation();
    initializeDiskPresentation();
    initializePatternPresentation();
    initializeFacePresentation();
    initializeEventPresentation();
    initializeAnimePresentation();
    initializeEffectPresentation();
    initializeAudioPresentation();
    initializeItemPresentation();
    initializeTournamentPresentation();
    initializeGraphPresentation();
    textEvents_.clear();
    graphicsRecorder_.beginEpoch();
    classicSaveTemplate_.reset();
    menuSelection_.reset();
    dialogSelection_.reset();
    dialogSelections_.clear();
    randomSamplesForTesting_.clear();
    retailTimerSeedsForTesting_.clear();
    nameInMouseInput_.reset();
    nameInSkipRequested_ = false;
    hostWaitResumeNative_.clear();
    keyAnyWaitPhase_ = KeyAnyWaitPhase::None;
    pendingBbloopMainLoopRestart_.reset();
    retailRng_.reset();
    tickScheduler_.start();
    hostTick60_.reset();
    iconSearchNext_ = 0;
    scriptsLoaded_ = 0;
    totalSteps_ = 0;
    totalNativeCalls_ = 0;
    mushaPresentationSerial_ = 0;
    runtime_.setVariable("PM2_HOST_MUSHA_DISPLAY", 0);
    loadHistory_.clear();
    nativeApi_.clearFallbackCallCounts();
    lastResult_ = {};
    active_ = true;
    loadProgram({normalized(std::move(entry))});
}

void Pc98ScriptSession::activateChildImage(PmBasicAbiState& state,
                                           Pc98ChildModule module) {
    const auto debugSnapshot = static_cast<std::uint16_t>(
        static_cast<std::uint32_t>(readVariable(state, "CHILDDEMO")));
    childRuntime_.activate(module, debugSnapshot);
    const auto identity = childRuntime_.identity();
    if (module == Pc98ChildModule::NameIn) {
        // A fresh load starts MAINLP at the family-name prompt. Retrying
        // the same yielded call does not activate a new child.
        writeVariable(state, "PM2_NAMEIN_ACTIVE", 0);
        nameInMouseInput_.reset();
        nameInSkipRequested_ = false;
    }
    if (module == Pc98ChildModule::Ending) {
        // KOSO10/MAINLP.ASM static words are reinitialized with each new COM
        // image. Keep the parent-owned PARC(3,1) backing bytes and presentation
        // pages intact; reset only mirrors of the module's own data words.
        constexpr std::array<std::pair<std::string_view, std::int32_t>, 21>
            endingDataDefaults{{
                {"PM2_ENDING_EDITOR_OFFSET", 0},
                {"PM2_ENDING_EDITOR_SEGMENT", 0},
                {"PM2_ENDING_WORK_OFFSET", 0},
                {"PM2_ENDING_WORK_SEGMENT", 0},
                {"PM2_OPENING_EDITOR_OFFSET", 0},
                {"PM2_OPENING_EDITOR_SEGMENT", 0},
                {"PM2_OPENING_EDITOR_WORK_OFFSET", 0},
                {"PM2_OPENING_EDITOR_WORK_SEGMENT", 0},
                {"PM2_ENDING_LINE_HEIGHT", 22},
                {"PM2_ENDING_TEXT_X", 0},
                {"PM2_ENDING_TEXT_Y", 0},
                {"PM2_ENDING_SCROLL_WAIT", 4},
                {"PM2_ENDING_SCROLL_COUNT", 100},
                {"PM2_ENDING_SCROLL_STEP", 2},
                {"PM2_ENDING_SCROLL_X_BYTES", 10},
                {"PM2_ENDING_SCROLL_Y", 140},
                {"PM2_ENDING_SCROLL_WIDTH_BYTES", 60},
                {"PM2_ENDING_SCROLL_HEIGHT", 200},
                {"PM2_ENDING_PRINT_LINE_COUNT", 10},
                {"PM2_ENDING_CENTER_COLUMNS", 0},
                {"PM2_ENDING_RIGHTCUT_COLUMNS", 0},
            }};
        for (const auto& [name, value] : endingDataDefaults) {
            writeVariable(state, std::string(name), value);
        }
        writeVariable(state, "PM2_ENDING_ANIM_SELECTOR", 0);
        writeVariable(state, "PM2_ENDING_ANIM_FRAME", 0);
        writeVariable(state, "PM2_ENDING_PRINT_SCROLL_PHASE", 0);
        writeVariable(state, "PM2_ENDING_PRINT_SCROLL_STEPS", 0);
    }
    writeVariable(state, "PM2_CHILD_ENDING_LOADED",
                  module == Pc98ChildModule::Ending ? 1 : 0);
    // Retain the legacy checkpoint field, but do not invent a second child owner.
    writeVariable(state, "PM2_OPENING_ENDING_CHILD_SEEN", 0);
    writeVariable(state, "PM2_DISK_CHILD_LOADED",
                  module == Pc98ChildModule::DiskTool ? 1 : 0);
    writeVariable(state, "PM2_DISK_CHILD_DEBUGXX",
                  module == Pc98ChildModule::DiskTool ? identity.debugSnapshot : 0);
    if (module == Pc98ChildModule::DiskTool) {
        // KOSO11/DSKTOOL.ASM initializes EXIT_STATUS at COM image load.
        writeVariable(state, "PM2_DISK_CHILD_EXIT_STATUS", 0);
        // WIDCMND.ASM: TBL_CMND_OFF DW 9 DUP(0), SLC_CMND DW 0.
        writeVariable(state, "PM2_MAIN_COMMAND_INITIALIZED", 1);
        writeVariable(state, "PM2_MAIN_COMMAND_ACTIVE", 0);
        writeVariable(state, "PM2_MAIN_COMMAND_SELECTED", 0);
        for (int index = 0; index < 9; ++index)
            writeVariable(state, indexedName("PM2_MAIN_COMMAND_ENABLED", index), 1);
    }
}

std::optional<std::string> Pc98ScriptSession::parentVisualTextAt(
    std::int32_t segment, std::int32_t offset) const {
    return guestBuffers_.visualTextAt(segment, offset);
}

namespace {
struct TimerWordBinding {
    std::size_t index;
    const char* remaining;
    const char* active;
};
constexpr TimerWordBinding sourceTimerBindings[] = {
    {0, "PM2_VSYNC_MAIN_REMAINING", "PM2_VSYNC_MAIN_ACTIVE"},
    {1, "PM2_TIMER1_REMAINING", "PM2_TIMER1_ACTIVE"},
    {2, "PM2_TIMER2_REMAINING", "PM2_TIMER2_ACTIVE"},
    {3, "PM2_TIMER4_REMAINING", "PM2_TIMER4_ACTIVE"},
    {6, "PM2_TIMER7_REMAINING", "PM2_TIMER7_ACTIVE"},
};
constexpr TimerWordBinding timer8Mirrors[] = {
    {7, "PM2_MUSHA_SHIFT_WAIT", "PM2_MUSHA_SHIFT_WAIT_ACTIVE"},
    {7, "PM2_MUSHA_SELECT_WAIT", "PM2_MUSHA_SELECT_WAIT_ACTIVE"},
    {7, "PM2_MUSHA_CAMP_WAIT", "PM2_MUSHA_CAMP_WAIT_ACTIVE"},
};
bool isTimer8Mirror(std::string_view name) noexcept {
    for (const auto& binding : timer8Mirrors)
        if (name == binding.remaining) return true;
    return false;
}
} // namespace

void Pc98ScriptSession::importSourceTimerWords() noexcept {
    for (const auto& binding : sourceTimerBindings)
        tickScheduler_.setCounter(binding.index,
            static_cast<std::uint16_t>(runtime_.variable(binding.remaining)));
    tickScheduler_.setCounter(4, static_cast<std::uint16_t>(mushaRuntime_.state().remaining_time));
    tickScheduler_.setCounter(5, hostInput_.buttonDelayTimer());
    tickScheduler_.setCounter(7, mushaRuntime_.timer8());
}

void Pc98ScriptSession::projectSourceTimerWords() noexcept {
    // The VM bindings are the legacy storage at foreground boundaries;
    // TMINT performs exactly one mutation of each WORD before projection.
    for (const auto& binding : sourceTimerBindings) {
        const auto remaining = tickScheduler_.counter(binding.index);
        if (runtime_.variable(binding.remaining) != remaining)
            runtime_.setVariable(binding.remaining, remaining);
        if (runtime_.variable(binding.active) != (remaining != 0))
            runtime_.setVariable(binding.active, remaining != 0);
    }
    hostInput_.setButtonDelayTimer(tickScheduler_.counter(5));
    mushaRuntime_.projectSourceTimers(tickScheduler_.counter(4),
        tickScheduler_.counter(7), tickScheduler_.tick());
    for (const auto& binding : timer8Mirrors) {
        const auto remaining = tickScheduler_.counter(7);
        if (runtime_.variable(binding.remaining) != remaining)
            runtime_.setVariable(binding.remaining, remaining);
        // These ACTIVE words describe the individual native phase, not the
        // timer itself. Do not activate unrelated phases when VSYNC8 is set.
        if (remaining == 0 && runtime_.variable(binding.active) != 0)
            runtime_.setVariable(binding.active, 0);
    }
    if (runtime_.variable("PM2_WIDDDEMO_WAIT_ACTIVE") != 0)
        runtime_.setVariable("PM2_WIDDDEMO_WAIT_REMAINING", tickScheduler_.counter(0));
}

void Pc98ScriptSession::advanceSourceMusicInterrupt() noexcept {
    // DMUSIC INTMUS executes after INTPLT, independent of PCM queue timing.
    const auto fade = static_cast<std::uint16_t>(runtime_.variable("FOUT_TIMER"));
    if (fade == 0) return;
    runtime_.setVariable("FOUT_TIMER", fade - 1);
    audio_.fadeTicksRemaining = fade - 1;
    if (fade == 1 && (runtime_.variable("FLAG_MIDI_ENABLE") == 1 ||
                      runtime_.variable("FLAG_FM_ENABLE") == 1)) {
        audio_.command = RetailAudioCommandKind::Stop;
        audio_.currentNumber = -1;
        audio_.currentResource.clear();
        audio_.playing = false;
        audio_.fading = false;
        ++audio_.serial;
        pendingAudioCommands_.push_back(audio_);
        runtime_.setVariable("PM2_AUDIO_SERIAL", static_cast<std::int32_t>(audio_.serial & 0x7fffffffULL));
        runtime_.setVariable("PM2_AUDIO_COMMAND", static_cast<std::int32_t>(audio_.command));
        runtime_.setVariable("PM2_AUDIO_NUMBER", -1);
        runtime_.setVariable("PM2_AUDIO_PLAYING", 0);
        runtime_.setVariable("PM2_AUDIO_FADING", 0);
        runtime_.setStringVariable("PM2_AUDIO_RESOURCE", {});
    }
}

void Pc98ScriptSession::advanceSourceInterrupt() noexcept {
    importSourceTimerWords();
    tickScheduler_.setKeyTable(hostInput_.keyTable());
    tickScheduler_.setPaletteInterrupt(runtime_.variable("PM2_PC98_PALETTE_IRQ_ATTACHED") == 1);
    const auto& events = tickScheduler_.advance();
    if (events.empty()) return;
    projectSourceTimerWords();
    // The disabled ASM jump-set entry points have no translated production
    // caller. The model still preserves the J==1 branch's callback bypass.
    if (events.back() == Pc98TickEvent::Jump) return;
    // pmdvrt is not a game-thread callback in the host audio backend.
    // F3 clear has already been applied by TMINT, before KEYMUS.
    hostInput_.advanceKeyboardMouseIrq();
    advanceVideoEffectSourceTick();
    advanceSourceMusicInterrupt();
    // MSWWAT's foreground loop re-arms the shared VSYNCC at each expiry.
    // Replay these boundaries even when the host batches several IRQs.
    if (runtime_.variable("PM2_MSWWAT_ACTIVE") != 0) {
        auto remaining = tickScheduler_.counter(0);
        if (remaining == 0) {
            runtime_.setVariable("PM2_MSWWAT_PHASE",
                runtime_.variable("PM2_MSWWAT_PHASE") == 0 ? 1 : 0);
            tickScheduler_.setCounter(0, 20);
            runtime_.setVariable("PM2_VSYNC_MAIN_REMAINING", 20);
            runtime_.setVariable("PM2_VSYNC_MAIN_ACTIVE", 1);
            remaining = 20;
        }
        runtime_.setVariable("PM2_MSWWAT_TICK_IN_CYCLE",
            20 - std::clamp<int>(remaining, 0, 20));
    }
    if (interactive_ && runtime_.variable("WIDDDEMO") == 55 &&
        runtime_.variable("PM2_WIDDDEMO_WAIT_ACTIVE") != 0 &&
        mushaRuntime_.active() && mushaRuntime_.state().rpg_mode &&
        mushaRuntime_.state().remaining_time == 0 &&
        !mushaRuntime_.waitingForMovementInput() && !mushaRuntime_.state().walk_vram_flag) {
        // Only the outer phase-zero MAP_MOVE_LOOP can preempt a new read.
        runtime_.setVariable("PM2_WIDDDEMO_WAIT_ACTIVE", 0);
        runtime_.setVariable("PM2_WIDDDEMO_WAIT_REMAINING", 2);
    }
}

void Pc98ScriptSession::setHostTick60(std::uint64_t tick) noexcept {
    // Legacy API name; production uses PC-98 GDC cadence, test hosts may
    // supply a deterministic nominal-60 clock. Never use presentation FPS.
    if (hostTick60_ && tick < *hostTick60_) return;
    if (!hostTick60_) {
        tickScheduler_.establishOrigin(tick);
        // First sample describes the already elapsed origin, not replay of
        // palette/audio/key callbacks (stage1_rng_replay contract).
        mushaRuntime_.projectSourceTimers(static_cast<std::uint16_t>(mushaRuntime_.state().remaining_time),
            mushaRuntime_.timer8(), tickScheduler_.tick());
    } else if (tickScheduler_.running()) {
        const auto elapsed = tick - *hostTick60_;
        for (std::uint64_t n = 0; n < elapsed; ++n) advanceSourceInterrupt();
    }
    // Always consume host time while stopped. Resume never replays missed IRQs.
    hostTick60_ = tick;
    wwMushaAdapter_.set_host_tick(tickScheduler_.tick());
}

void Pc98ScriptSession::saveSourceTimerValues() noexcept {
    importSourceTimerWords();
    tickScheduler_.saveValues();
}

void Pc98ScriptSession::loadSourceTimerValues() noexcept {
    importSourceTimerWords(); // keep current VSYNC8, which TMVLOD excludes
    tickScheduler_.loadValues();
    projectSourceTimerWords();
}

void Pc98ScriptSession::setHostKeyPressed(Pc98HostKey key,
                                           bool pressed) noexcept {
    hostInput_.setKeyPressed(key, pressed);
    const auto& keys = hostInput_.keyTable();
    tickScheduler_.setKeyTable(keys);
    if (!hostInput_.keyboardScanningEnabled()) return;
    // V98KEYBO KEYINT_EXIT also clears the same timer words immediately,
    // not only at the next TMINT. Never inject PLUS or acknowledge a wait.
    if ((keys[4] & 0x40U) != 0U) clearSourceWaitTimers();
    // V98KEYBO.ASM:353-365. The first three exact matrix bytes arm
    // STOP; ESC + keypad divide in addition unlocks the developer shops.
    // A release IRQ does not clear the latched IDBG word.
    if (keys[8] == 0x02 && keys[15] == 0x04 && keys[5] == 0x02) {
        hostInput_.setStopKeyEnabled(true);
        if (keys[0] == 0x01 && keys[1] == 0x10) {
            runtime_.setVariable("IDBG[5]", 1);
            developerShopsOwnsLatch_ = false; // original keyboard unlock owns the latch
        }
    }
}

void Pc98ScriptSession::clearSourceWaitTimers() noexcept {
    importSourceTimerWords();
    tickScheduler_.clearWaitTimers();
    projectSourceTimerWords();
}

void Pc98ScriptSession::clearHostKeys() noexcept {
    hostInput_.clearKeys();
    tickScheduler_.setKeyTable(hostInput_.keyTable());
}

void Pc98ScriptSession::setHostMousePosition(int x, int y) noexcept {
    hostInput_.setPhysicalMousePosition(x, y);
}

void Pc98ScriptSession::setHostMouseButtons(bool leftDown,
                                            bool rightDown) noexcept {
    hostInput_.setPhysicalMouseButtons(leftDown, rightDown);
    if (!leftDown && !rightDown) itemPageReleasePending_ = false;
}

void Pc98ScriptSession::setKeyboardMouseEnabled(bool enabled) noexcept {
    hostInput_.setKeyboardMouseEnabled(enabled);
}

void Pc98ScriptSession::syncSourcePaletteSkipWords() noexcept {
    const auto& guest = runtime_.guestMemory();
    if (!guest.containsSymbol("CRTSKP")) return; // older saved VM image
    const auto base = guest.resolveWord("CRTSKP");
    for (std::size_t i=0; i<palette_.sourceSkipWords.size(); ++i) {
        palette_.sourceSkipWords[i] = guest.read16(
            static_cast<PmGuestAddress>(base + i*2U));
    }
}

void Pc98ScriptSession::commitEfcPalettePhase() noexcept {
    const auto& effectState = videoEffects_.state();
    if (!effectState.hasPaletteSnapshot) return;
    commitSourcePalettePhase(static_cast<Pc98EfcSelector>(effectState.selector),
                             effectState.phase, effectState.originalPalette);
}

void Pc98ScriptSession::commitSourcePalettePhase(
    Pc98EfcSelector selector, int phase, const Pc98HsbPalette& sourceColors) noexcept {
    syncSourcePaletteSkipWords();
    const auto& sourceTable = palette_.tables[0];
    if (!sourceTable.active || !sourceTable.hasSourceHsb) return;
    auto& display = palette_.committedDisplay;
    if (!display.active) display = sourceTable;
    if (!display.active || !display.hasSourceHsb) return;
    phase = std::clamp(phase, 0, 20);
    // Execute the same PLTSET.ASM C1PLPSET that FEDIN/FEDOUT/WHTIN/WHTOUT
    // call: two groups of eight, source-code order, signed WORD arithmetic,
    // and direct C1SETCLR writes. CRX values are those in force for this
    // frame, before the separate PLTEFC step-increment updates them.
    int contrast = 100;
    int brightness = 100;
    int white = 0;
    int hueOffset = 0;
    switch (selector) {
    case Pc98EfcSelector::FadeIn:
    case Pc98EfcSelector::InterruptFadeIn:
        brightness = phase * 5; break;
    case Pc98EfcSelector::FadeOut:
    case Pc98EfcSelector::InterruptFadeOut:
        brightness = (20 - phase) * 5; break;
    case Pc98EfcSelector::WhiteIn:
    case Pc98EfcSelector::InterruptWhiteIn:
        contrast = phase * 5; white = 100 - phase * 5; break;
    case Pc98EfcSelector::WhiteOut:
    case Pc98EfcSelector::InterruptWhiteOut:
        contrast = (20 - phase) * 5; white = phase * 5; break;
    case Pc98EfcSelector::Black:
        brightness = 0; break;
    case Pc98EfcSelector::White:
        white = 100; break;
    case Pc98EfcSelector::Down50Percent:
        contrast = 50; brightness = 50; break;
    case Pc98EfcSelector::BrightnessIn:
        contrast = 50 + phase * 5; brightness = contrast; break;
    case Pc98EfcSelector::BrightnessOut:
        contrast = 100 - phase * 5; brightness = contrast; break;
    case Pc98EfcSelector::ColorBack:
        hueOffset = phase * 20; white = phase * 4; break;
    case Pc98EfcSelector::ColorReturn:
        hueOffset = 180 - phase * 20; white = 36 - phase * 4; break;
    case Pc98EfcSelector::FastWhite:
        white = phase <= 3 ? phase * 20 : (6 - phase) * 20; break;
    case Pc98EfcSelector::NormalColor: break;
    case Pc98EfcSelector::WhiteFlash:
        if (phase > 9) break;
        if (phase == 0 || (phase - 1) % 3 == 0) {
            hueOffset = runtime_.variable("CRXVEW");
            contrast = runtime_.variable("CRXCNS");
            brightness = runtime_.variable("CRXBRI");
            white = runtime_.variable("CRXWHI");
        } else if ((phase - 1) % 3 == 1) {
            contrast = 10; brightness = 100; white = 60;
        } else {
            brightness = 30;
        }
        break;
    default: return;
    }
    const asm98::PaletteEditWords edit{
        static_cast<std::uint16_t>(hueOffset),
        static_cast<std::uint16_t>(contrast),
        static_cast<std::uint16_t>(brightness),
        static_cast<std::uint16_t>(white)};
    // PLTSET.ASM:CRTSKP is a CODE01 DATA WORD array; retain its values as
    // state and the current CLR globals across skipped output slots.
    const auto frameRegisters = asm98::c1plpset(
        sourceColors, edit, palette_.sourceCodeSlots,
        palette_.sourceSkipWords,
        Pc98Hsb{static_cast<std::uint16_t>(runtime_.variable("CLRVEW")),
                static_cast<std::uint16_t>(runtime_.variable("CLRCNS")),
                static_cast<std::uint16_t>(runtime_.variable("CLRBRI"))}, [&](std::uint16_t code, Pc98Hsb color) {
            setPc98DisplayPaletteEntry(palette_, sourceTable, code, color);
        });
    // Keep PLTEFC's source CRX globals at the values left by each routine.
    // In particular WHTFLS pushes and restores the inherited values around
    // every white/dark pulse, so that selector deliberately leaves them alone.
    switch (selector) {
    case Pc98EfcSelector::FadeIn:
        runtime_.setVariable("CRXVEW", 0);
        runtime_.setVariable("CRXCNS", 100);
        runtime_.setVariable("CRXBRI", phase * 5);
        runtime_.setVariable("CRXWHI", 0);
        break;
    case Pc98EfcSelector::FadeOut:
        runtime_.setVariable("CRXVEW", 0);
        runtime_.setVariable("CRXCNS", 100);
        runtime_.setVariable("CRXBRI", (20 - phase) * 5);
        runtime_.setVariable("CRXWHI", 0);
        break;
    case Pc98EfcSelector::WhiteIn:
        runtime_.setVariable("CRXVEW", 0);
        runtime_.setVariable("CRXCNS", phase * 5);
        runtime_.setVariable("CRXBRI", 100);
        runtime_.setVariable("CRXWHI", 100 - phase * 5);
        break;
    case Pc98EfcSelector::WhiteOut:
        runtime_.setVariable("CRXVEW", 0);
        runtime_.setVariable("CRXCNS", (20 - phase) * 5);
        runtime_.setVariable("CRXBRI", 100);
        runtime_.setVariable("CRXWHI", phase * 5);
        break;
    case Pc98EfcSelector::Black:
        runtime_.setVariable("CRXVEW", 0);
        runtime_.setVariable("CRXCNS", 100);
        runtime_.setVariable("CRXBRI", 0);
        runtime_.setVariable("CRXWHI", 0);
        break;
    case Pc98EfcSelector::White:
        runtime_.setVariable("CRXVEW", 0);
        runtime_.setVariable("CRXCNS", 100);
        runtime_.setVariable("CRXBRI", 100);
        runtime_.setVariable("CRXWHI", 100);
        break;
    case Pc98EfcSelector::BrightnessIn: {
        const auto step = std::min(phase, 10);
        runtime_.setVariable("CRXVEW", 0);
        runtime_.setVariable("CRXCNS", 50 + step * 5);
        runtime_.setVariable("CRXBRI", 50 + step * 5);
        runtime_.setVariable("CRXWHI", 0);
        break;
    }
    case Pc98EfcSelector::BrightnessOut: {
        const auto step = std::min(phase, 10);
        runtime_.setVariable("CRXVEW", 0);
        runtime_.setVariable("CRXCNS", 100 - step * 5);
        runtime_.setVariable("CRXBRI", 100 - step * 5);
        runtime_.setVariable("CRXWHI", 0);
        break;
    }
    case Pc98EfcSelector::ColorBack: {
        const auto step = std::min(phase, 9);
        runtime_.setVariable("CRXVEW", step * 20);
        runtime_.setVariable("CRXCNS", 100);
        runtime_.setVariable("CRXBRI", 100);
        runtime_.setVariable("CRXWHI", step * 4);
        break;
    }
    case Pc98EfcSelector::ColorReturn: {
        const auto step = std::min(phase, 9);
        runtime_.setVariable("CRXVEW", 180 - step * 20);
        runtime_.setVariable("CRXCNS", 100);
        runtime_.setVariable("CRXBRI", 100);
        runtime_.setVariable("CRXWHI", 36 - step * 4);
        break;
    }
    case Pc98EfcSelector::FastWhite: {
        const auto step = std::min(phase, 6);
        const auto white = step <= 3 ? step * 20 : (6 - step) * 20;
        runtime_.setVariable("CRXVEW", 0);
        runtime_.setVariable("CRXCNS", 100);
        runtime_.setVariable("CRXBRI", 100);
        runtime_.setVariable("CRXWHI", white);
        break;
    }
    case Pc98EfcSelector::Down50Percent:
        runtime_.setVariable("CRXVEW", 0);
        runtime_.setVariable("CRXCNS", 50);
        runtime_.setVariable("CRXBRI", 50);
        runtime_.setVariable("CRXWHI", 0);
        break;
    default:
        break;
    }
    // FEDIN/FEDOUT and WHTFLS/WHTIN/WHTOUT call C1PLPSET. That source
    // routine leaves CLRCDE plus CLRVEW/CLRCNS/CLRBRI from its last
    // non-skipped palette slot. CRTSKP is a persistent CODE01 WORD array;
    // the shipped DATA is zero, but skipped slots must retain earlier CLR*.
    // Keep these source globals in step with the committed palette; later
    // palette routines consume them (for example, COLFUL/EFC(6)).
    const bool writesSourceColorGlobals =
        selector <= Pc98EfcSelector::WhiteOut ||
        (selector >= Pc98EfcSelector::Black &&
         selector <= Pc98EfcSelector::FastWhite) ||
        selector == Pc98EfcSelector::Down50Percent ||
        (selector >= Pc98EfcSelector::InterruptFadeOut &&
         selector <= Pc98EfcSelector::InterruptWhiteOut);
    if (writesSourceColorGlobals) {
        runtime_.setVariable("CLRCDE", frameRegisters.lastCode);
        runtime_.setVariable("CLRVEW", frameRegisters.lastHsb.hue);
        runtime_.setVariable("CLRCNS", frameRegisters.lastHsb.saturation);
        runtime_.setVariable("CLRBRI", frameRegisters.lastHsb.brightness);
    }
    display.revision = nextPc98PaletteRevision(display.revision);
}

void Pc98ScriptSession::commitSourcePaletteTable(const Pc98PaletteTable& table) noexcept {
    if (!table.active || !table.hasSourceHsb) return;
    syncSourcePaletteSkipWords();
    const auto registers = commitSourceC1PlSet(palette_, table, priorClrRegisters(runtime_));
    runtime_.setVariable("PM2_PALETTE_COMMITTED_RECORD", table.record);
    runtime_.setVariable("PM2_PALETTE_COMMITTED_VALID", 1);
    runtime_.setVariable("CLRCDE", registers.lastCode);
    runtime_.setVariable("CLRVEW", registers.lastHsb.hue);
    runtime_.setVariable("CLRCNS", registers.lastHsb.saturation);
    runtime_.setVariable("CLRBRI", registers.lastHsb.brightness);
}

void Pc98ScriptSession::stageResidentPaletteRecord(
    PmBasicAbiState& state, std::int32_t table, std::int32_t record) {
    // PT_PALET_SET and PT_PALET_SETONLY both execute P_BANK 101.
    // The script's MY_PUT_BANK and LOADPAT_BANKNUM are not modified.
    selectedPatternBank_ = 101;
    video_.legacyWritePage().selectedBank = 101;
    writeVariable(state, "PM2_PTBK_BANK", 101);
    table = std::clamp(table, 0, 7);
    writeVariable(state, indexedName("PM2_PALET_RECORD", table),
                  std::clamp(record, 0, 15));
    palette_.selectedTarget = table;
    palette_.selectedRecord = record;
    auto& target = palette_.tables[static_cast<std::size_t>(table)];
    const auto revision = nextPc98PaletteRevision(target.revision);
    std::string error;
    if (record >= 0 && record < 16) {
        const auto index = static_cast<std::size_t>(record);
        // PICTUER.ASM PT_PALET_SET selects P_BANK_PALET, the resident
        // PM2.EXE bank-101 PALET.PT1. PTPLT's transient resource records
        // are a different bank and must never shadow this selection.
        target = pc98ResidentPaletteBank()[index];
        applyPc98PaletteOutputMode(
            target, readVariable(state, "PM2_P98F_DISPLAY_MODE"));
        palette_.lastResource = "PALET.PT1";
    } else {
        target = Pc98PaletteTable{};
        error = "PC-98 resident PALET.PT1 record is outside 0..15";
    }
    target.revision = revision;
    writeVariable(state, "PM2_PALETTE_ACTIVE", error.empty() ? 1 : 0);
    writeStringVariable(state, "PM2_PALETTE_RESOURCE",
                        palette_.lastResource);
    writeStringVariable(state, "PM2_PALETTE_LAST_ERROR_TEXT", error);
}

void Pc98ScriptSession::applyMushaPalette(PmBasicAbiState& state, int record) {
    // WIDMUSYA PALET_DAYLIGHT/NIGHT stops the previous overlap while its
    // endpoint still refers to the old table, then loads table zero.
    stopInterruptEfcPaletteTransition();
    stopMushaPaletteTransition();
    stageResidentPaletteRecord(state, 0, record);
    // NORMIN -> C1PLSET(0) -> XXDKCMMD(0). The display palette is shared
    // by the entire PC-98 screen, including field windows and text.
    commitSourcePaletteTable(palette_.tables[0]);
    writeVariable(state, "PM2_PC98_MESSAGE_MODE", 0);
}

// WIDMUSYA PALET_OV_LAP -> PLTOLS/PLTINTSPD(4)/PLTINTSW.
// The VM numeric variables are kept in sync with the palette tables;
// keep the source fixed-point accumulators there, rather than in host time.
void Pc98ScriptSession::startMushaPaletteTransition(
    PmBasicAbiState& state, int from, int to) {
    // PALET_OV_LAP stages the new endpoints, then PLTOLS replaces the
    // active interpolation. Unlike PALET_DAYLIGHT/NIGHT it has no PLTINTSTP.
    const auto& previous = videoEffects_.state();
    if (previous.active &&
        previous.selector >= static_cast<int>(Pc98EfcSelector::InterruptFadeOut) &&
        previous.selector <= static_cast<int>(Pc98EfcSelector::InterruptWhiteOut)) {
        videoEffects_.finishEfc();
    }
    stageResidentPaletteRecord(state, 1, from);
    stageResidentPaletteRecord(state, 0, to);
    commitSourcePaletteTable(palette_.tables[1]); // PLTOLS initial C1PLSET.
    palette_.tables[3] = palette_.tables[1]; // PLTOLS_SUB COMN_PLT=3.
    constexpr std::array<const char*, 3> components{"H", "S", "B"};
    for (std::size_t i = 0; i < 16; ++i) {
        const auto a = palette_.tables[1].sourceHsb[i];
        const auto b = palette_.tables[0].sourceHsb[i];
        const std::array<int, 3> start{a.hue, a.saturation, a.brightness};
        const std::array<int, 3> end{b.hue, b.saturation, b.brightness};
        for (std::size_t c = 0; c < components.size(); ++c) {
            const auto key = std::string("PM2_PC98_MUSHA_PLT_") + components[c];
            // PLTOL_DEV shifts the 16-bit difference six times, then IDIV.
            const auto delta = static_cast<std::int16_t>(
                static_cast<std::uint16_t>((end[c] - start[c]) * 64));
            runtime_.setVariable(indexedName(key + "_STEP", i), delta / 20);
            runtime_.setVariable(indexedName(key + "_FLOT", i), start[c] * 64);
        }
    }
    // PLTOLS_SUB ends its palette reads with C1PLGET(OLCOLE). C1PLGET
    // updates CLR* even for a color that C1PLSET skips on output.
    const auto registers = asm98::c1plget(palette_.tables[0].sourceHsb,
                                         palette_.sourceCodeSlots);
    writeVariable(state, "CLRCDE", registers.lastCode);
    writeVariable(state, "CLRVEW", registers.lastHsb.hue);
    writeVariable(state, "CLRCNS", registers.lastHsb.saturation);
    writeVariable(state, "CLRBRI", registers.lastHsb.brightness);
    writeVariable(state, "PM2_PC98_MESSAGE_MODE", 0);
    // WIDMUSYA.ASM PALET_OV_LAP calls PLTINTSPD(4) before PLTINTSW.
    // PLTINTSPD stores INT_V_INTERVAL=(AX+1)&7. This global is *not*
    // reset by TMVPLT(0), PLTINTSTP or the later PLTINTSW: subsequent
    // EFC(20..23) effects must continue to run at the new interval.
    runtime_.setVariable("PM2_PC98_PALETTE_INTERVAL", (4 + 1) & 7);
    runtime_.setVariable("PM2_PC98_MUSHA_PLT_ACTIVE", 1);
    runtime_.setVariable("PM2_PC98_MUSHA_PLT_COUNT", 0);
    runtime_.setVariable("PM2_PC98_MUSHA_PLT_REMAINING", 20);
    runtime_.setVariable("PM2_PC98_PALETTE_IRQ_ATTACHED", 1);
}

void Pc98ScriptSession::stopMushaPaletteTransition() noexcept {
    if (runtime_.variable("PM2_PC98_MUSHA_PLT_ACTIVE") == 0) return;
    // PLTINTSTP commits the exact end table, including when interrupted.
    commitSourcePaletteTable(palette_.tables[0]);
    runtime_.setVariable("PM2_PC98_MUSHA_PLT_ACTIVE", 0);
    // PLTINTSTP stops palette interpolation without detaching TMVPLT.
}

void Pc98ScriptSession::stopInterruptEfcPaletteTransition() noexcept {
    const auto& effect = videoEffects_.state();
    if (!effect.active ||
        effect.selector < static_cast<int>(Pc98EfcSelector::InterruptFadeOut) ||
        effect.selector > static_cast<int>(Pc98EfcSelector::InterruptWhiteOut)) {
        return;
    }

    const auto selector = static_cast<Pc98EfcSelector>(effect.selector);
    const auto endIndex =
        selector == Pc98EfcSelector::InterruptFadeOut ||
                selector == Pc98EfcSelector::InterruptWhiteOut
            ? 1U : 0U;
    commitSourcePaletteTable(palette_.tables[endIndex]);

    // PLTINTSTP sets STPOFF and commits OLCOLE, but leaves TMVPLT attached.
    // INTPLT only detaches it after PLTOLT reaches its ordinary endpoint.
    videoEffects_.finishEfc();
}

void Pc98ScriptSession::advanceMushaPaletteTransition() noexcept {
    if (runtime_.variable("PM2_PC98_MUSHA_PLT_ACTIVE") == 0) return;
    const auto count = runtime_.variable("PM2_PC98_MUSHA_PLT_COUNT") + 1;
    const auto interval = runtime_.variable("PM2_PC98_PALETTE_INTERVAL") & 7;
    runtime_.setVariable("PM2_PC98_MUSHA_PLT_COUNT", count < interval ? count : 0);
    if (count < interval) return;
    const auto remaining = runtime_.variable("PM2_PC98_MUSHA_PLT_REMAINING");
    if (remaining == 0) {
        stopMushaPaletteTransition();
        // INTPLT detaches even when oscillator enable flags remain set.
        runtime_.setVariable("PM2_PC98_PALETTE_IRQ_ATTACHED", 0);
        return;
    }
    // PLTOLT publishes the previous work palette before updating it.
    commitSourcePaletteTable(palette_.tables[3]);
    auto& work = palette_.tables[3];
    constexpr std::array<const char*, 3> components{"H", "S", "B"};
    for (std::size_t i = 0; i < 16; ++i) {
        std::array<std::uint16_t, 3> value{};
        for (std::size_t c = 0; c < components.size(); ++c) {
            const auto key = std::string("PM2_PC98_MUSHA_PLT_") + components[c];
            const auto floatKey = indexedName(key + "_FLOT", i);
            const auto next = static_cast<std::uint16_t>(
                runtime_.variable(floatKey) +
                runtime_.variable(indexedName(key + "_STEP", i)));
            runtime_.setVariable(floatKey, next);
            value[c] = next >> 6U; // source SHR, not rounded interpolation.
        }
        setPc98PaletteEntry(work, i, Pc98Hsb{value[0], value[1], value[2]});
    }
    work.revision = nextPc98PaletteRevision(work.revision);
    runtime_.setVariable("PM2_PC98_MUSHA_PLT_REMAINING", remaining - 1);
}

void Pc98ScriptSession::prepareInterruptEfcPaletteTransition() noexcept {
    const auto selector = static_cast<Pc98EfcSelector>(
        videoEffects_.state().selector);
    const auto& source = palette_.tables[0];
    if (!source.active || !source.hasSourceHsb ||
        selector < Pc98EfcSelector::InterruptFadeOut ||
        selector > Pc98EfcSelector::InterruptWhiteOut) {
        return;
    }

    const bool white = selector == Pc98EfcSelector::InterruptWhiteIn ||
                       selector == Pc98EfcSelector::InterruptWhiteOut;
    auto makeEndpoint = [white](Pc98PaletteTable table) {
        for (std::size_t index = 0; index < table.sourceHsb.size(); ++index) {
            auto color = table.sourceHsb[index];
            if (white) {
                color.saturation = 0;
                color.brightness = 100;
            } else {
                color.brightness = 0;
            }
            setPc98PaletteEntry(table, index, color);
        }
        return table;
    };

    const bool transitionOut =
        selector == Pc98EfcSelector::InterruptFadeOut ||
        selector == Pc98EfcSelector::InterruptWhiteOut;
    auto start = transitionOut ? source : makeEndpoint(source);
    auto end = transitionOut ? makeEndpoint(source) : source;
    start.record = 3;
    end.record = transitionOut ? 1 : source.record;
    start.revision = nextPc98PaletteRevision(
        palette_.tables[transitionOut ? 3U : 1U].revision);
    end.revision = nextPc98PaletteRevision(
        palette_.tables[1].revision);

    if (transitionOut) {
        palette_.tables[1] = std::move(end);
        palette_.tables[3] = std::move(start);
    } else {
        start.record = 1;
        palette_.tables[1] = start;
        start.record = 3;
        palette_.tables[3] = std::move(start);
    }

    const auto& actualStart = palette_.tables[3];
    const auto& actualEnd = palette_.tables[
        transitionOut ? 1U : 0U];
    constexpr std::array<const char*, 3> components{"H", "S", "B"};
    for (std::size_t index = 0; index < actualStart.sourceHsb.size(); ++index) {
        const std::array<std::uint16_t, 3> from{
            actualStart.sourceHsb[index].hue,
            actualStart.sourceHsb[index].saturation,
            actualStart.sourceHsb[index].brightness};
        const std::array<std::uint16_t, 3> to{
            actualEnd.sourceHsb[index].hue,
            actualEnd.sourceHsb[index].saturation,
            actualEnd.sourceHsb[index].brightness};
        for (std::size_t component = 0; component < components.size();
             ++component) {
            const auto differenceWord = static_cast<std::uint16_t>(
                static_cast<std::uint32_t>(to[component]) -
                static_cast<std::uint32_t>(from[component]));
            const auto scaledWord = static_cast<std::uint16_t>(
                static_cast<std::uint32_t>(differenceWord) << 6U);
            const auto signedScaled = scaledWord <= 0x7fffU
                ? static_cast<std::int32_t>(scaledWord)
                : static_cast<std::int32_t>(scaledWord) - 0x10000;
            const auto prefix = std::string("PM2_PC98_EFC_PLT_") +
                                components[component];
            const auto suffix = "_" + std::to_string(index);
            runtime_.setVariable(prefix + "_STEP" + suffix,
                                 signedScaled / 20);
            runtime_.setVariable(
                prefix + "_FLOT" + suffix,
                static_cast<std::uint16_t>(
                    static_cast<std::uint32_t>(from[component]) << 6U));
        }
    }

    // IN finishes with C1PLGET(0); OUT reads table 1 before the
    // endpoint edit. C1PLGET uses the live shared PLTNUM words.
    const auto registers = asm98::c1plget(source.sourceHsb,
                                         palette_.sourceCodeSlots);
    runtime_.setVariable("CLRCDE", registers.lastCode);
    runtime_.setVariable("CLRVEW", registers.lastHsb.hue);
    runtime_.setVariable("CLRCNS", registers.lastHsb.saturation);
    runtime_.setVariable("CLRBRI", registers.lastHsb.brightness);
}

void Pc98ScriptSession::advanceInterruptEfcPaletteTransition() noexcept {
    const auto selector = static_cast<Pc98EfcSelector>(
        videoEffects_.state().selector);
    if (!videoEffects_.state().active ||
        selector < Pc98EfcSelector::InterruptFadeOut ||
        selector > Pc98EfcSelector::InterruptWhiteOut) {
        return;
    }

    const auto phase = videoEffects_.state().phase;
    if (phase >= 20U) {
        const auto endIndex =
            selector == Pc98EfcSelector::InterruptFadeOut ||
                    selector == Pc98EfcSelector::InterruptWhiteOut
                ? 1U : 0U;
        commitSourcePaletteTable(palette_.tables[endIndex]);
        videoEffects_.finishEfc();
        // PLTOLT sets STPOFF, then INTPLT calls TMVPLT(0) without checking
        // whether the P10/P567 flags remain set.
        runtime_.setVariable("PM2_PC98_PALETTE_IRQ_ATTACHED", 0);
        return;
    }

    // PLTOLT displays COMN_PLT before PLT_MUL advances its fixed-point words.
    commitSourcePaletteTable(palette_.tables[3]);
    auto& work = palette_.tables[3];
    constexpr std::array<const char*, 3> components{"H", "S", "B"};
    for (std::size_t index = 0; index < work.sourceHsb.size(); ++index) {
        std::array<std::uint16_t, 3> value{};
        for (std::size_t component = 0; component < components.size();
             ++component) {
            const auto prefix = std::string("PM2_PC98_EFC_PLT_") +
                                components[component];
            const auto suffix = "_" + std::to_string(index);
            const auto flotName = prefix + "_FLOT" + suffix;
            const auto stepName = prefix + "_STEP" + suffix;
            const auto fixedWord = static_cast<std::uint16_t>(
                static_cast<std::uint32_t>(runtime_.variable(flotName)) +
                static_cast<std::uint32_t>(runtime_.variable(stepName)));
            runtime_.setVariable(flotName, fixedWord);
            value[component] = static_cast<std::uint16_t>(fixedWord >> 6U);
        }
        setPc98PaletteEntry(work, index,
                            Pc98Hsb{value[0], value[1], value[2]});
    }
    work.revision = nextPc98PaletteRevision(work.revision);
    videoEffects_.advancePhase();
    // INTPLT increments INT_V_COUNT and executes PLTOLT once its
    // threshold reaches INT_V_INTERVAL. The zero WORD threshold executes
    // on every IRQ, so represent it as one eligible source tick.
    videoEffects_.setWaitTicks(std::max(1, runtime_.variable(
        "PM2_PC98_PALETTE_INTERVAL") & 7));
    effect_.active = true;
    effect_.kind = kPc98PaletteRegisterEffectKind;
    if (selector == Pc98EfcSelector::InterruptWhiteIn) {
        effect_.level = 255 - static_cast<int>(videoEffects_.state().phase) * 255 / 20;
    } else {
        effect_.level = static_cast<int>(videoEffects_.state().phase) * 255 / 20;
    }
}

void Pc98ScriptSession::advanceVideoEffectSourceTick() noexcept {
    const auto effectAtTickStart = videoEffects_.state();
    const bool asynchronousPaletteEffect = effectAtTickStart.active &&
        effectAtTickStart.selector >= 20 && effectAtTickStart.selector <= 23;
    if (!asynchronousPaletteEffect) {
        // Synchronous EFC DSPWAIT uses the same VSYNCC word as text and
        // scroll, including TMINT's F3 clear. Do not run a second countdown.
        const bool synchronousPaletteWait = effectAtTickStart.active &&
            lastResult_.nativeCall && lastResult_.nativeCall->name == "EFC" &&
            lastResult_.detail == "EFC source timer wait";
        videoEffects_.advanceSourceTick(!synchronousPaletteWait);
        if (synchronousPaletteWait) {
            videoEffects_.setWaitTicks(std::max(0, runtime_.variable(
                "PM2_VSYNC_MAIN_REMAINING")));
        }
    }

    const bool paletteInterruptAttached =
        runtime_.variable("PM2_PC98_PALETTE_IRQ_ATTACHED") == 1;
    bool p10OddCountExit = false;
    if (paletteInterruptAttached) {
        // INTPLT invokes C1SETCLR for hardware codes 11 and 5..7.
        // Those writes are not dependent on the currently selected PT1 table.
        bool displayChanged = false;
        if (runtime_.variable("PM2_PC98_PALETTE_P10_ATTACHED") != 0) {
            auto brightness = runtime_.variable("PM2_PC98_P10_BRIGHTNESS");
            auto step = runtime_.variable("PM2_PC98_P10_STEP");
            auto count = runtime_.variable("PM2_PC98_P10_COUNT") + 1;
            brightness += step;
            if (count >= 40) {
                count = 0;
                step = -step;
            }
            runtime_.setVariable("PM2_PC98_P10_BRIGHTNESS", brightness);
            runtime_.setVariable("PM2_PC98_P10_STEP", step);
            runtime_.setVariable("PM2_PC98_P10_COUNT", count);
            p10OddCountExit = (count & 1) != 0;
            if (!p10OddCountExit) {
                runtime_.setVariable("CLRCDE", 11);
                runtime_.setVariable("CLRVEW", 23);
                runtime_.setVariable("CLRCNS", 100);
                runtime_.setVariable("CLRBRI", brightness);
                pc98WriteDirectDisplayColor(
                    palette_, 11U,
                    Pc98Hsb{23U, 100U, static_cast<std::uint16_t>(
                                           std::clamp(brightness, 0, 100))});
                displayChanged = true;
            }
        }
        if (!p10OddCountExit &&
            runtime_.variable("PM2_PC98_PALETTE_567_ATTACHED") != 0) {
            constexpr std::array<int, 3> entries{5, 6, 7};
            for (std::size_t index = 0; index < entries.size(); ++index) {
                const auto suffix = std::to_string(entries[index]);
                const auto brightnessName = "PM2_PC98_P567_BRI" + suffix;
                const auto stepName = "PM2_PC98_P567_STEP" + suffix;
                const auto countName = "PM2_PC98_P567_COUNT" + suffix;
                auto brightness = runtime_.variable(brightnessName);
                auto step = runtime_.variable(stepName);
                auto count = runtime_.variable(countName) - 1;
                brightness += step;
                if (count <= 0) {
                    step = -step;
                    count = 10;
                }
                runtime_.setVariable(brightnessName, brightness);
                runtime_.setVariable(stepName, step);
                runtime_.setVariable(countName, count);
                if (entries[index] == 7) {
                    runtime_.setVariable("CLRCDE", 8);
                    runtime_.setVariable("CLRVEW", 220);
                    runtime_.setVariable("CLRCNS", 20);
                    runtime_.setVariable("CLRBRI", brightness);
                }
                pc98WriteDirectDisplayColor(
                    palette_, static_cast<std::size_t>(entries[index]),
                    Pc98Hsb{220U, 20U, static_cast<std::uint16_t>(
                                            std::clamp(brightness, 0, 100))});
                displayChanged = true;
            }
        }
        if (displayChanged) {
            palette_.committedDisplay.revision = nextPc98PaletteRevision(
                palette_.committedDisplay.revision);
        }
        // INTPLT writes P10/P567 before PLTOLT. Its odd P10 branch exits
        // the interrupt before the overlap counter is advanced.
        if (!p10OddCountExit) advanceMushaPaletteTransition();
    }

    // INTPLT returns on an odd P10 count before P567 and PLTOLT. TMVPLT(0)
    // also prevents the asynchronous palette work callback from running.
    if (asynchronousPaletteEffect) {
        videoEffects_.advanceSourceTick(paletteInterruptAttached &&
                                        !p10OddCountExit);
    }
    // INTPLT returns on an odd P10 count before P567/PLTOLT. TMVPLT(0)
    // also prevents the asynchronous palette work callback from running.
    if (p10OddCountExit || !paletteInterruptAttached) return;

    if (!asynchronousPaletteEffect ||
        videoEffects_.state().waitTicks > 0) {
        return;
    }
    advanceInterruptEfcPaletteTransition();
}

void Pc98ScriptSession::setClassicSaveDirectory(
    std::filesystem::path directory) {
    classicSaveDirectory_ = std::move(directory);
}

bool Pc98ScriptSession::submitNewGameSetupMouse(
    Pc98NameInMouseInput input) noexcept {
    if (runtime_.variable("PM2_NAMEIN_ACTIVE") == 0 || nameInMouseInput_ ||
        nameInSkipRequested_) {
        return false;
    }
    nameInMouseInput_ = input;
    return true;
}

bool Pc98ScriptSession::submitNewGameSetupSkip() noexcept {
    if (runtime_.variable("PM2_NAMEIN_ACTIVE") == 0 || nameInMouseInput_ ||
        nameInSkipRequested_ ||
        runtime_.variable("PM2_NAMEIN_STAGE") !=
            static_cast<int>(NewGameSetupStage::FamilyName) ||
        runtime_.variable("PM2_NAMEIN_PROMPT") != 0) {
        return false;
    }
    nameInSkipRequested_ = true;
    return true;
}

void Pc98ScriptSession::processNameInChild(PmBasicAbiState& state) {
    NewGameSetupState setup;
    const auto restoreSetup = [&]() {
        const auto stage = readVariable(state, "PM2_NAMEIN_STAGE");
        setup.stage = stage >= static_cast<int>(NewGameSetupStage::FamilyName) &&
                              stage <= static_cast<int>(NewGameSetupStage::Complete)
                          ? static_cast<NewGameSetupStage>(stage)
                          : NewGameSetupStage::FamilyName;
        setup.familyName = readStringVariable(state, "PM2_NAMEIN_FAMILY");
        setup.daughterName = readStringVariable(state, "PM2_NAMEIN_DAUGHTER");
        setup.nameBuffer = readStringVariable(state, "PM2_NAMEIN_BUFFER");
        setup.namePrompt = readVariable(state, "PM2_NAMEIN_PROMPT");
        setup.guardianAge = readVariable(state, "PM2_NAMEIN_AGE");
        setup.guardianAgeHasInput =
            readVariable(state, "PM2_NAMEIN_AGE_HAS_INPUT") != 0;
        setup.bloodType = readVariable(state, "PM2_NAMEIN_BLOOD");
        setup.daughterBirthday = {
            readVariable(state, "PM2_NAMEIN_GIRL_YEAR"),
            readVariable(state, "PM2_NAMEIN_GIRL_MONTH"),
            readVariable(state, "PM2_NAMEIN_GIRL_DAY"),
        };
        setup.guardianBirthday = {
            readVariable(state, "PM2_NAMEIN_GUARDIAN_YEAR"),
            readVariable(state, "PM2_NAMEIN_GUARDIAN_MONTH"),
            readVariable(state, "PM2_NAMEIN_GUARDIAN_DAY"),
        };
        setup.calendarStartYear = readVariable(state, "PM2_NAMEIN_START_YEAR");
        setup.calendarStartMonth = readVariable(state, "PM2_NAMEIN_START_MONTH");
    };
    const auto storeSetup = [&]() {
        writeVariable(state, "PM2_NAMEIN_STAGE", static_cast<int>(setup.stage));
        writeStringVariable(state, "PM2_NAMEIN_FAMILY", setup.familyName);
        writeStringVariable(state, "PM2_NAMEIN_DAUGHTER", setup.daughterName);
        writeStringVariable(state, "PM2_NAMEIN_BUFFER", setup.nameBuffer);
        writeVariable(state, "PM2_NAMEIN_PROMPT", setup.namePrompt);

        writeVariable(state, "PM2_NAMEIN_AGE", setup.guardianAge);
        writeVariable(state, "PM2_NAMEIN_AGE_HAS_INPUT",
                      setup.guardianAgeHasInput ? 1 : 0);
        writeVariable(state, "PM2_NAMEIN_BLOOD", setup.bloodType);
        writeVariable(state, "PM2_NAMEIN_GIRL_YEAR", setup.daughterBirthday.year);
        writeVariable(state, "PM2_NAMEIN_GIRL_MONTH", setup.daughterBirthday.month);
        writeVariable(state, "PM2_NAMEIN_GIRL_DAY", setup.daughterBirthday.day);
        writeVariable(state, "PM2_NAMEIN_GUARDIAN_YEAR",
                      setup.guardianBirthday.year);
        writeVariable(state, "PM2_NAMEIN_GUARDIAN_MONTH",
                      setup.guardianBirthday.month);
        writeVariable(state, "PM2_NAMEIN_GUARDIAN_DAY",
                      setup.guardianBirthday.day);
        writeVariable(state, "PM2_NAMEIN_START_YEAR", setup.calendarStartYear);
        writeVariable(state, "PM2_NAMEIN_START_MONTH", setup.calendarStartMonth);
    };

    if (readVariable(state, "PM2_NAMEIN_ACTIVE") == 0) {
        setup.stage = NewGameSetupStage::FamilyName;
        setup.calendarStartYear = 1200;
        setup.calendarStartMonth = 1;
        writeVariable(state, "PM2_NAMEIN_ACTIVE", 1);
        storeSetup();
    } else {
        restoreSetup();
    }

    if (nameInSkipRequested_) {
        nameInSkipRequested_ = false;
        if (setup.stage == NewGameSetupStage::FamilyName && setup.namePrompt == 0) {
            writeVariable(state, "PM2_NAMEIN_ACTIVE", 0);
            writeVariable(state, "PM2_NAMEIN_STAGE",
                          static_cast<int>(NewGameSetupStage::Inactive));
            state.ax = 0;
            state.bx = 0;
            return;
        }
    }

    if (nameInMouseInput_) {
        const auto input = *nameInMouseInput_;
        nameInMouseInput_.reset();
        const auto target = hitTestNewGameSetup(
            setup, input.xBytes, input.yScanline, input.cancel);
        if (target) (void)applyNewGameSetupTarget(setup, *target);
        storeSetup();
    }

    if (setup.stage == NewGameSetupStage::Complete) {
        // KOSO9 MAINLP passes its private TABLE_NAME_SET to the parent
        // CHILD.ASM NAMEIN_SET gate. Publish its destination fields only.
        writeStringVariable(state, "NAME_FIRST", setup.daughterName);
        writeStringVariable(state, "NAME_FAMILY", setup.familyName);
        writeVariable(state, "P_BORTHYEAR", setup.daughterBirthday.year);
        writeVariable(state, "P_BORTHMONTH", setup.daughterBirthday.month);
        writeVariable(state, "P_BORTHDAY", setup.daughterBirthday.day);
        writeVariable(state, "P_BLOOD", setup.bloodType);
        writeVariable(state, "P_NENREI", 10);
        writeVariable(state, "P_BORTHYEAR[1]", setup.guardianBirthday.year);
        writeVariable(state, "P_BORTHMONTH[1]", setup.guardianBirthday.month);
        writeVariable(state, "P_BORTHDAY[1]", setup.guardianBirthday.day);
        writeVariable(state, "P_NENREI[1]", setup.guardianAge);
        writeVariable(state, "PM2_NAMEIN_ACTIVE", 0);
        writeVariable(state, "PM2_NAMEIN_STAGE",
                      static_cast<int>(NewGameSetupStage::Complete));
        state.ax = 0;
        state.bx = 0;
        return;
    }

    state.ax = 0;
    state.yield = true;
    state.yieldReason = "NAMEIN setup input";
    state.repeatOnYield = true;
}

void Pc98ScriptSession::initializeTextPresentation() {
    runtime_.setVariable("PM2_TX_CURRENT", 1);
    runtime_.setVariable("PM2_TX_STYLE_CURRENT", 1);
    runtime_.setVariable("PM2_TX_BUFFER_SIZE_MODE", 0);
    runtime_.setVariable("PM2_TX_BUFFER_CAPACITY", 65500);
    // KOSO4/WIDTEXT.ASM's 19 retail text styles all declare CHR_SIZE=0.
    // TXTSZ must never write this independent VTXSIZ projection.
    runtime_.setVariable("PM2_TX_GLYPH_SIZE", 0);
    runtime_.setVariable("PM2_TX_SHOW_COUNT", 0);
    runtime_.setVariable("FLAG_TIMER1", 0);
    runtime_.setVariable("WAIT_TIMER1", 0);
    runtime_.setVariable("TALKDEMO", 0);
    runtime_.setVariable("WIDTDEMOWAIT", 60); // WIDTEXT resident default
    runtime_.setVariable("PM2_TEXT_VSYNC_ABI", 1);
    runtime_.setVariable("PM2_VISUAL_VSYNC_ABI", 1);
    runtime_.setVariable("PM2_TX_TIMER", 0);
    runtime_.setVariable("PM2_TX_PAC", 0);
    runtime_.setVariable("PM2_TX_RENDER_ACTIVE", 0);
    runtime_.setVariable("PM2_TX_RENDER_OFFSET", 0);
    runtime_.setVariable("PM2_TX_RENDER_WINDOW", 0);
    runtime_.setVariable("PM2_TX_GLYPH_WAIT_COUNT", 0);
    runtime_.setVariable("PM2_TX_LAST_GLYPH_WAIT_TICKS", 0);
    runtime_.setStringVariable("PM2_TX_RENDER_TEXT", {});
    runtime_.setStringVariable("PM2_TX_RENDER_NATIVE", {});
    runtime_.setVariable("PM2_TX_EVENT_COUNT", 0);
    runtime_.setVariable("PM2_TXFRAME_LAST_ERROR", 0);
    runtime_.setStringVariable("PM2_TXFRAME_LAST_ERROR_TEXT", {});
    runtime_.setVariable("PM2_TXFRAME_FACE_RASTERIZED", 0);
    runtime_.setVariable("PM2_TXFRAME_FACE_X", 0);
    runtime_.setVariable("PM2_TXFRAME_FACE_Y", 0);
    runtime_.setVariable("PM2_TXFRAME_FACE_WIDTH", 0);
    runtime_.setVariable("PM2_TXFRAME_FACE_HEIGHT", 0);
    runtime_.setVariable("PM2_TXFRAME_FACE_FRAME_NUMBER", 0);
    runtime_.setVariable("PM2_TXFRAME_FACE_PIXEL_COUNT", 0);
    runtime_.setVariable("PM2_TXFRAME_FACE_LAST_ERROR", 0);
    runtime_.setStringVariable("PM2_TXFRAME_FACE_RESOURCE", {});
    runtime_.setStringVariable("PM2_TXFRAME_FACE_LAST_ERROR_TEXT", {});
    runtime_.setVariable("PM2_TXTEXT_LAST_ERROR", 0);
    runtime_.setStringVariable("PM2_TXTEXT_LAST_ERROR_TEXT", {});
    runtime_.setVariable("PM2_VISUAL_CAPTURE_ACTIVE", 0);
    runtime_.setVariable("PM2_VISUAL_SOURCE_LINE", 0);
    runtime_.setStringVariable("PM2_VISUAL_TEXT", {});
    runtime_.setStringVariable("PM2_VISUAL_SOURCE_SCRIPT", {});
    runtime_.setStringVariable("PM2_TX_LAST", {});
    runtime_.setStringVariable("PM2_TX_LAST_SOURCE_SCRIPT", {});
    runtime_.setVariable("PM2_TX_LAST_SOURCE_LINE", 0);
    for (std::size_t type = 1; type < kTextWindowDefaults.size(); ++type) {
        const auto id = static_cast<std::int32_t>(type);
        const auto& defaults = kTextWindowDefaults[type];
        runtime_.setVariable(textKey("OPEN", id), 0);
        runtime_.setVariable(textKey("SOURCE_RASTERIZED", id), 0);
        runtime_.setVariable(textKey("BACKUP_BANK", id),
                             kTextWindowPatternBanks[type]);
        runtime_.setVariable(textKey("BACKUP_FIRST", id), 0);
        runtime_.setVariable(textKey("BACKUP_COUNT", id), 0);
        runtime_.setVariable(textKey("BACKUP_ACTIVE", id), 0);
        runtime_.setVariable(textKey("X", id), defaults.x);
        runtime_.setVariable(textKey("Y", id), defaults.y);
        runtime_.setVariable(textKey("WIDTH", id), defaults.width);
        runtime_.setVariable(textKey("HEIGHT", id), defaults.height);
        runtime_.setVariable(textKey("FACE", id), defaults.facePosition);
        const auto& face = textFaceDefault(id);
        runtime_.setVariable(textKey("FACE_X", id), face.xBytes);
        runtime_.setVariable(textKey("FACE_Y", id), face.y);
        runtime_.setVariable(textKey("FACE_WIDTH", id), face.widthBytes);
        runtime_.setVariable(textKey("FACE_HEIGHT", id), face.height);
        // Exact WIDTEXT WINDOW_STYLE face flag and backup anchors (not
        // always face origin minus a constant, e.g. inactive face styles).
        static constexpr std::array<int,20> backupX{0,38,3,63,0,1,1,38,1,49,38,63,0,3,3,63,12,61,1,1};
        static constexpr std::array<int,20> backupY{0,267,160,262,0,1,1,267,1,282,267,262,0,30,160,262,234,234,1,1};
        runtime_.setVariable(textKey("FACE_BACKUP", id), id == 17 ? 2 : face.backup ? 1 : 0);
        runtime_.setVariable(textKey("FACE_BACKUP_X", id), backupX[type]);
        runtime_.setVariable(textKey("FACE_BACKUP_Y", id), backupY[type]);
        for (const auto* field : {"X", "Y", "FACE", "FACE_X", "FACE_Y", "FACE_WIDTH",
                                  "FACE_HEIGHT", "FACE_BACKUP", "FACE_BACKUP_X", "FACE_BACKUP_Y", "WIDTH"})
            runtime_.setVariable(textKey(std::string("RESIDENT_") + field, id),
                                 runtime_.variable(textKey(field, id)));
        runtime_.setVariable(textKey("COLUMNS", id), defaults.columns);
        runtime_.setVariable(textKey("ROWS", id), defaults.rows);
        const auto cursor = textCursorDefault(id, defaults);
        runtime_.setVariable(textKey("TEXT_X", id), cursor.xBytes);
        runtime_.setVariable(textKey("TEXT_Y", id), cursor.yScanline);
        runtime_.setVariable(textKey("SCROLL_BASE_X", id), cursor.xBytes);
        runtime_.setVariable(textKey("SCROLL_BASE_Y", id), cursor.yScanline);
        runtime_.setVariable(textKey("LINE_STEP", id),
                             cursor.lineStepScanlines);
        runtime_.setVariable(textKey("GLYPH_COLOR", id),
                             kTextCharacterColors[type]);
        runtime_.setVariable(textKey("BACKGROUND_STYLE", id),
                             kTextBackgroundColors[type]);
        runtime_.setVariable(textKey("CLEAR_ACTIVE", id), 0);
        runtime_.setVariable(textKey("CLEAR_X", id), cursor.xBytes);
        runtime_.setVariable(textKey("CLEAR_Y", id), cursor.yScanline);
        runtime_.setStringVariable(textKey("BUFFER", id), {});
        runtime_.setStringVariable(textKey("PENDING", id), {});
    }
}

void Pc98ScriptSession::initializeFacePresentation() {
    face_ = RetailFaceState{};
    face_.bank = 5;
    face_.record = -1;
    face_.layer = 1;
    runtime_.setVariable("PM2_TXFACE_ACTIVE", 0);
    runtime_.setVariable("PM2_TXFACE_RASTERIZED", 0);
    runtime_.setVariable("PM2_TXFACE_WINDOW", 0);
    runtime_.setVariable("PM2_TXFACE_BANK", face_.bank);
    runtime_.setVariable("PM2_TXFACE_RECORD", face_.record);
    runtime_.setVariable("PM2_TXFACE_X", 0);
    runtime_.setVariable("PM2_TXFACE_Y", 0);
    runtime_.setVariable("PM2_TXFACE_SOURCE_X", 0);
    runtime_.setVariable("PM2_TXFACE_SOURCE_Y", 0);
    runtime_.setVariable("PM2_TXFACE_WIDTH", 0);
    runtime_.setVariable("PM2_TXFACE_HEIGHT", 0);
    runtime_.setVariable("PM2_TXFACE_MODE", 0);
    runtime_.setVariable("PM2_TXFACE_LAYER", face_.layer);
    runtime_.setVariable("PM2_TXFACE_MASK", 0);
    runtime_.setVariable("PM2_TXFACE_PALETTE", 0);
    runtime_.setVariable("PM2_TXFACE_PIXEL_COUNT", 0);
    runtime_.setVariable("PM2_TXFACE_VISIBLE_PIXELS", 0);
    runtime_.setVariable("PM2_TXFACE_LAST_ERROR", 0);
    runtime_.setStringVariable("PM2_TXFACE_LAST_ERROR_TEXT", {});
    runtime_.setStringVariable("PM2_TXFACE_LAST_RESOURCE", {});
    runtime_.setStringVariable("PM2_TXFACE_SOURCE_SCRIPT", {});
    runtime_.setVariable("PM2_TXFACE_SOURCE_LINE", 0);
}

void Pc98ScriptSession::initializeEventPresentation() {
    event_ = RetailEventState{};
    event_.record = -1;
    event_.xBytes = 10;
    event_.y = 200;
    event_.widthBytes = 25;
    event_.height = 128;
    runtime_.setVariable("PM2_EVENT_ACTIVE", 0);
    runtime_.setVariable("PM2_EVENT_FUNCTION", 0);
    runtime_.setVariable("PM2_EVENT_TYPE", 0);
    runtime_.setVariable("PM2_EVENT_X", event_.xBytes);
    runtime_.setVariable("PM2_EVENT_Y", event_.y);
    runtime_.setVariable("PM2_EVENT_WIDTH", event_.widthBytes);
    runtime_.setVariable("PM2_EVENT_HEIGHT", event_.height);
    runtime_.setVariable("PM2_EVENT_SAVE_BANK", 0);
    runtime_.setVariable("PM2_EVENT_DISK_BANK", 0);
    runtime_.setVariable("PM2_EVENT_RECORD", -1);
    runtime_.setVariable("PM2_EVENT_BACKUP_OFFSET", -1);
    runtime_.setVariable("PM2_EVENT_BACKUP_BYTES", 0);
    runtime_.setVariable("PM2_EVENT_PIXEL_COUNT", 0);
    runtime_.setVariable("PM2_EVENT_VISIBLE_PIXELS", 0);
    runtime_.setStringVariable("PM2_EVENT_LAST_RESOURCE", {});
    runtime_.setStringVariable("PM2_EVENT_SOURCE_SCRIPT", {});
    runtime_.setVariable("PM2_EVENT_SOURCE_LINE", 0);
}

void Pc98ScriptSession::initializeAnimePresentation() {
    anime_ = RetailAnimeState{};
    anime_.windowType = 0;
    anime_.xBytes = 4;
    anime_.y = 200;
    anime_.widthBytes = 40;
    anime_.height = 128;
    anime_.cropWidthBytes = anime_.widthBytes;
    anime_.cropHeight = anime_.height;
    constexpr std::size_t kWorkPixels = 640U * 400U;
    anime_.basePixels.assign(kWorkPixels, 0U);
    anime_.baseAlpha.assign(kWorkPixels, 0U);
    anime_.workingPixels.assign(kWorkPixels, 0U);
    anime_.workingAlpha.assign(kWorkPixels, 0U);
    anime_.presentedPixels.assign(
        static_cast<std::size_t>(anime_.widthBytes * 8) *
            static_cast<std::size_t>(anime_.height), 0U);
    anime_.presentedAlpha.assign(anime_.presentedPixels.size(), 0U);
    runtime_.setVariable("PM2_ANIME_ACTIVE", 0);
    runtime_.setVariable("PM2_ANIME_TIMING_CONFIGURED", 0);
    runtime_.setVariable("PM2_PICTUER_LOAD_BANK", 0);
    runtime_.setVariable("PM2_ANIME_FUNCTION", 0);
    runtime_.setVariable("PM2_ANIME_TYPE", 0);
    runtime_.setVariable("PM2_ANIME_BANK", 0);
    runtime_.setVariable("PM2_ANIME_X", anime_.xBytes);
    runtime_.setVariable("PM2_ANIME_Y", anime_.y);
    runtime_.setVariable("PM2_ANIME_WIDTH", anime_.widthBytes);
    runtime_.setVariable("PM2_ANIME_HEIGHT", anime_.height);
    runtime_.setVariable("PM2_ANIME_CROP_X", 0);
    runtime_.setVariable("PM2_ANIME_CROP_Y", 0);
    runtime_.setVariable("PM2_ANIME_CROP_WIDTH", anime_.cropWidthBytes);
    runtime_.setVariable("PM2_ANIME_CROP_HEIGHT", anime_.cropHeight);
    runtime_.setVariable("PM2_ANIME_PATTERN_RECORD", -1);
    runtime_.setStringVariable("PM2_ANIME_BACKGROUND_RESOURCE", {});
}

void Pc98ScriptSession::initializeEffectPresentation() {
    effect_ = RetailEffectState{};
    videoEffects_ = Pc98VideoEffects{};
    tickScheduler_ = Pc98TickScheduler{};
    hostInput_ = Pc98HostInput{};
    runtime_.setVariable("PM2_PC98_MUSHA_PLT_ACTIVE", 0);
    runtime_.setVariable("PM2_PC98_MUSHA_PALETTE_WALK_PENDING", 0);
    // PLTEFC.ASM DATA INT_V_INTERVAL DW 2; PLTINTSPD changes the saved
    // value, and neither PLTINTSW nor the OFF selector restores this default.
    runtime_.setVariable("PM2_PC98_PALETTE_INTERVAL", 2);
    runtime_.setVariable("PM2_EFFECT_ACTIVE", 0);
    runtime_.setVariable("PM2_EFFECT_LAST", 0);
    runtime_.setVariable("PM2_EFFECT_KIND", 0);
    runtime_.setVariable("PM2_EFFECT_LEVEL", 0);
    runtime_.setVariable("PM2_EFFECT_COLOR", 0);
    runtime_.setVariable("PM2_EFFECT_ARG1", 0);
    runtime_.setVariable("PM2_EFFECT_ARG2", 0);
    runtime_.setVariable("PM2_EFFECT_ARG3", 0);
    runtime_.setStringVariable("PM2_EFFECT_SOURCE_SCRIPT", {});
    runtime_.setVariable("PM2_EFFECT_SOURCE_LINE", 0);
    runtime_.setVariable("PM2_PC98_PALETTE_IRQ_ATTACHED", 0);
    runtime_.setVariable("PM2_PC98_PALETTE_P10_ATTACHED", 0);
    runtime_.setVariable("PM2_PC98_PALETTE_567_ATTACHED", 0);
    // PLTEFC.ASM:1657-1667 DATA is initialized at executable load, not on
    // EFC(18) reattachment. Leaving these VM variables absent made the first
    // INTPLT use zero brightness and zero step instead of the source's
    // 100/-1 P10 oscillator. Reattachment must retain oscillator phase.
    runtime_.setVariable("PM2_PC98_P10_BRIGHTNESS", 100);
    runtime_.setVariable("PM2_PC98_P10_STEP", -1);
    runtime_.setVariable("PM2_PC98_P10_COUNT", 0);
    constexpr std::array<int, 3> original567Colors{5, 6, 7};
    constexpr std::array<int, 3> original567Brightness{100, 79, 79};
    constexpr std::array<int, 3> original567Steps{-3, -3, 3};
    constexpr std::array<int, 3> original567Counts{10, 3, 7};
    for (std::size_t i = 0; i < original567Colors.size(); ++i) {
        const auto suffix = std::to_string(original567Colors[i]);
        runtime_.setVariable("PM2_PC98_P567_BRI" + suffix,
                             original567Brightness[i]);
        runtime_.setVariable("PM2_PC98_P567_STEP" + suffix,
                             original567Steps[i]);
        runtime_.setVariable("PM2_PC98_P567_COUNT" + suffix,
                             original567Counts[i]);
    }
    // KOSO2/PLTSET.ASM DATA defaults consumed by C1PLPSET and inherited by
    // WHTFLS before its first timed palette write.
    runtime_.setVariable("CRXVEW", 0);
    runtime_.setVariable("CRXCNS", 100);
    runtime_.setVariable("CRXBRI", 100);
    runtime_.setVariable("CRXWHI", 0);
}

void Pc98ScriptSession::initializeAudioPresentation() {
    audio_ = RetailAudioState{};
    pendingAudioCommands_.clear();
    audioRestoreBaseline_ = audio_;
    runtime_.setVariable("MUSIC_NUM", 0);
    runtime_.setVariable("NOW_MUSIC_NUM", 0);
    runtime_.setVariable("MUSIC_ONOFF", 0);
    runtime_.setVariable("FLAG_FM_ENABLE", 0);
    runtime_.setVariable("FLAG_MIDI_ENABLE", 0);
    runtime_.setVariable("FOUT_TIMER", 0);
    runtime_.setVariable("MIDI_SOUND_UNIT", 0);
    runtime_.setVariable("PM2_AUDIO_SERIAL", 0);
    runtime_.setVariable("PM2_AUDIO_COMMAND", 0);
    runtime_.setVariable("PM2_AUDIO_MUSIC_OP", -1);
    runtime_.setVariable("PM2_AUDIO_ARG", 0);
    runtime_.setVariable("PM2_AUDIO_MODE", audio_.musicMode);
    runtime_.setVariable("PM2_AUDIO_NUMBER", -1);
    runtime_.setVariable("PM2_AUDIO_EFFECT", -1);
    runtime_.setVariable("PM2_AUDIO_PLAYING", 0);
    runtime_.setVariable("PM2_AUDIO_FADING", 0);
    runtime_.setVariable("PM2_AUDIO_MIDI_INIT_MODE_PLUS_ONE", 0);
    runtime_.setStringVariable("PM2_AUDIO_RESOURCE", {});
}

void Pc98ScriptSession::initializeItemPresentation() {
    item_ = RetailItemPresentationState{};
    itemPageReleasePending_ = false;
    item_.xBytes = 54; item_.y = 120; // WID5LOCX/Y source defaults.
    runtime_.setVariable("FLAG_PAGECUR_EN", 0);
    runtime_.setVariable("PM2_WIDMULT_PENDING", 0);
    runtime_.setVariable("PM2_WIDMULT_FOCUS",-1);
    runtime_.setVariable("PM2_WIDMULT_GROUPS_VALID",0);
    runtime_.setVariable("PM2_WIDMULT_POINTER_MODE",0);
    runtime_.setVariable("PM2_WIDMULT_ARM",0);
    runtime_.setVariable("PM2_WIDMULT_BLINK_PHASE",0);
    runtime_.setVariable("PM2_ITEM_ACTIVE", 0);
    runtime_.setVariable("PM2_ITEM_FUNCTION", 0);
    runtime_.setVariable("PM2_ITEM_TYPE", 0);
    runtime_.setVariable("PM2_ITEM_X", item_.xBytes);
    runtime_.setVariable("PM2_ITEM_Y", item_.y);
    runtime_.setVariable("PM2_ITEM_WIDTH", item_.widthBytes);
    runtime_.setVariable("PM2_ITEM_HEIGHT", item_.height);
    runtime_.setVariable("PM2_ITEM_COUNT", 0);
    runtime_.setVariable("PM2_ITEM_PAGE", 0);
    runtime_.setVariable("PM2_ITEM_PAGE_COUNT", 0);
    runtime_.setVariable("PM2_ITEM_CANCEL", 1);
    runtime_.setVariable("PM2_ITEM_FUNCTION_ENABLED", 0);
    runtime_.setVariable("PM2_ITEM_PAGE_ENABLED", 0);
    runtime_.setVariable("PM2_ITEM_SELECTED", -1);
    runtime_.setVariable("BACKSAVE_BANK", 0);
    runtime_.setVariable("NORMAL_BANK", 0);
    runtime_.setVariable("BACK_SAVE_CNT", 0);
    runtime_.setVariable("BACK_COUNT", 0);
    runtime_.setVariable("PM2_WIDMULT_BACKUP_BANK", 0);
    runtime_.setVariable("PM2_WIDMULT_BACKUP_FIRST", -1);
    runtime_.setVariable("PM2_WIDMULT_BACKUP_COUNT", 0);
    runtime_.setVariable("PM2_WIDMULT_BACKUP_TYPE", 0);
    runtime_.setVariable("PM2_WIDMULT_BACKUP_ACTIVE", 0);
}

void Pc98ScriptSession::initializeTournamentPresentation() {
    tournament_ = RetailTournamentState{};
    tournamentElementAttributes_ = {};
    runtime_.setVariable("PM2_TOUR_SOURCE_RASTERIZED", 0);
    runtime_.setVariable("PM2_TOUR_NAME_ERROR_MASK_0", 0);
    runtime_.setVariable("PM2_TOUR_NAME_ERROR_MASK_1", 0);
    runtime_.setVariable("PM2_TOUR_ACTIVE", 0);
    runtime_.setVariable("PM2_TOUR_FUNCTION", 0);
    runtime_.setVariable("PM2_TOUR_ROUND", 0);
    runtime_.setVariable("PM2_TOUR_GROUP_COUNT", 0);
    runtime_.setVariable("PM2_TOUR_GROUP", 0);
    runtime_.setVariable("PM2_TOUR_RESULT_SIDE", 0);
}

void Pc98ScriptSession::initializeGraphPresentation() {
    graphFrameBackings_.clear();
    runtime_.setVariable("PM2_WIDGRAP_HDL_DIM", 5);
    runtime_.setVariable("PM2_WIDGRAP_HANDLE", 0);
    runtime_.setVariable("PM2_WIDGRAP_TYPE", 0);
    runtime_.setVariable("PM2_WIDGRAP_UPDATE_HANDLE", 0);
    runtime_.setVariable("PM2_GR_OPEN", 0);
    runtime_.setVariable("PM2_GR_WINDOW_TYPE", 0);
    runtime_.setVariable("PM2_GR_WINDOW_HANDLE", 0);
    runtime_.setVariable("PM2_GR_SAVE_BANK", 0);
    runtime_.setVariable("PM2_GR_NAME_ACTIVE", 0);
    runtime_.setVariable("PM2_GR_NAME_SOURCE_RASTERIZED", 0);
    runtime_.setVariable("PM2_GR_NAME_X", 0);
    runtime_.setVariable("PM2_GR_NAME_Y", 0);
    runtime_.setVariable("PM2_GR_NAME_COLOR", 15);
    runtime_.setVariable("PM2_GR_NAME_SIZE", 0);
    runtime_.setVariable("PM2_GR_NAME_WINDOW_TYPE", 0);
    runtime_.setVariable("PM2_GR_NAME_HANDLE", 0);
    runtime_.setStringVariable("PM2_GR_NAME", {});
    runtime_.setVariable("PM2_GR_NAME_COUNT", 0);
    runtime_.setVariable("PM2_GR_FACE_LOADED", 0);
    runtime_.setVariable("PM2_GR_FACE_X", 0);
    runtime_.setVariable("PM2_GR_FACE_Y", 0);
    runtime_.setVariable("PM2_GR_FACE_EXPRESSION", 0);
    runtime_.setVariable("PM2_GR_FACE_PIXEL_COUNT", 0);
    runtime_.setStringVariable("PM2_GR_LAST_RESOURCE", {});
    runtime_.setVariable("PM2_GRAPH_UPDATE_HANDLE", 0);
    runtime_.setVariable("PM2_GRAPH_UPDATE_RECORD", 0);
    runtime_.setVariable("PM2_GRAPH_UPDATE_VALUE", 0);
    for (std::int32_t handle = 1; handle <= 32; ++handle) {
        runtime_.setVariable(graphKey("ACTIVE", handle), 0);
        runtime_.setVariable(graphKey("KIND", handle), 0);
        runtime_.setVariable(graphKey("TYPE", handle), 0);
        runtime_.setVariable(graphKey("COUNT", handle), 0);
        runtime_.setVariable(graphKey("X", handle), 0);
        runtime_.setVariable(graphKey("Y", handle), 0);
    }
}

void Pc98ScriptSession::initializeDiskPresentation() {
    runtime_.setVariable("PM2_DISK_CHILD_LOADED", 0);
    runtime_.setVariable("PM2_DISK_CHILD_DEBUGXX", 0);
    runtime_.setVariable("PM2_DISK_OPEN", 0);
    // WIDDATSL.ASM initializes LINE_KOMOKU_SD from INI_LINE_KOMOKU_SD=2.
    // Callers such as SCNSYUGO may override this through PARC(2,9,line).
    runtime_.setVariable("PM2_DISK_SIDE_LINES", 2);
    runtime_.setVariable("PM2_DISK_SIDE_BACKUP_HEIGHT",67);
    runtime_.setVariable("PM2_DISK_LAST_OPERATION", 0);
    runtime_.setVariable("PM2_DISK_LAST_SLOT", 0);
    runtime_.setVariable("PM2_DISK_LAST_RESULT", 0);
    runtime_.setVariable("PM2_DISK_LAST_SELECTION", -1);
    runtime_.setVariable("PM2_DISK_CURSOR_SELECTION", -1);
    runtime_.setVariable("PM2_DISK_FLOPPY_SKIP",
                         provider_.resources().index().floppySkip() ? 1 : 0);
    runtime_.setVariable("PM2_DISK_SELECTED_DISK", 0);
    runtime_.setVariable("PM2_DISK_SELECTED_DRIVE", -1);
    for (std::size_t index = 0; index < 3U; ++index) {
        runtime_.setStringVariable(indexedName("PM2_DISK_HEADER", index), {});
        runtime_.setStringVariable(indexedName("PM2_DISK_HEADER_RAW", index),
                                   std::string(index == 0 ? 6U : 20U, '\0'));
    }
    runtime_.setStringVariable("PM2_DISK_MESSAGE_RAW", std::string(40U, '\0'));
    for (std::size_t slot = 1; slot <= 10U; ++slot) {
        runtime_.setVariable(indexedName("PM2_DISK_SLOT_OCCUPIED", slot), 0);
        runtime_.setVariable(indexedName("PM2_DISK_SLOT_DISPLAYED", slot), 0);
        runtime_.setVariable(indexedName("PM2_DISK_SLOT_YEAR", slot), 0);
        runtime_.setVariable(indexedName("PM2_DISK_SLOT_MONTH", slot), 0);
        runtime_.setVariable(indexedName("PM2_DISK_SLOT_WEEK", slot), 0);
        runtime_.setVariable(indexedName("PM2_DISK_SLOT_DAY", slot), 0);
        runtime_.setStringVariable(indexedName("PM2_DISK_SLOT_NAME", slot), {});
        runtime_.setStringVariable(indexedName("PM2_DISK_SLOT_MESSAGE", slot), {});
    }
    runtime_.setStringVariable("PM2_DISK_SIDE_MESSAGE", {});
    for(int slot=12;slot<=21;++slot)runtime_.setStringVariable(indexedName("PM2_DISK_SIDE_MESSAGE",slot),{});
    runtime_.setStringVariable("__PM2_FFDISK_NAME", {});
}

void Pc98ScriptSession::initializePatternPresentation() {
    patternBanks_.clear();
    video_.reset();
    mainCommandWindowBacking_ = {};
    palette_ = RetailPaletteState{};
    selectedPatternBank_ = 0;
    ptmdOverlapMode_ = 0;
    face_ = RetailFaceState{};
    face_.bank = 5;
    face_.record = -1;
    face_.layer = 1;
    virtualBackground_ = RetailBackgroundState{};
    virtualBackground_.width = 320;
    virtualBackground_.height = 400;
    virtualBackground_.alpha.assign(320U * 400U, 0U);
    girlBedBackground_ = RetailBackgroundState{};
    girlBedBackground_.width = 480;
    girlBedBackground_.height = 268;
    girlBedBackground_.alpha.assign(480U * 268U, 0U);
    patternDrawTarget_ = 0;
    girl_ = RetailGirlState{};
    girl_.width = 640;
    girl_.height = 400;
    girl_.indexedPixels.assign(640U * 400U, 0U);
    girl_.alpha.assign(girl_.indexedPixels.size(), 0U);

    runtime_.setVariable("PM2_PTBK_BANK", 0);
    runtime_.setVariable("MY_PUT_BANK", 0);
    runtime_.setVariable("PM2_PICTUER_NUM", 0);
    runtime_.setVariable("PM2_PT_OVERLAP_PENDING", 0);
    runtime_.setVariable("PM2_PT_OVERLAP_PHASE", 0);
    runtime_.setVariable("PM2_PTMD_MODE", 0);
    runtime_.setVariable("PM2_PT_ACTIVE", 0);
    runtime_.setVariable("PM2_PT_RECORD", -1);
    runtime_.setVariable("PM2_PT_X", 0);
    runtime_.setVariable("PM2_PT_Y", 0);
    runtime_.setVariable("PM2_PT_WIDTH", 640);
    runtime_.setVariable("PM2_PT_HEIGHT", 400);
    runtime_.setVariable("PM2_PT_FULL_SCREEN", 0);
    runtime_.setVariable("PM2_PT_PAGE", 0);
    runtime_.setVariable("PM2_PT_LAYER", 0);
    runtime_.setVariable("PM2_PIC_OVERLAP_PENDING", 0);
    runtime_.setVariable("PM2_PIC_OVERLAP_SOURCE_X", 0);
    runtime_.setVariable("PM2_PIC_OVERLAP_SOURCE_Y", 0);
    runtime_.setVariable("PM2_PIC_OVERLAP_DEST_X", 0);
    runtime_.setVariable("PM2_PIC_OVERLAP_DEST_Y", 0);
    runtime_.setVariable("PM2_PIC_OVERLAP_WIDTH", 0);
    runtime_.setVariable("PM2_PIC_OVERLAP_HEIGHT", 0);
    runtime_.setStringVariable("PM2_PIC_OVERLAP_SOURCE_SCRIPT", {});
    runtime_.setVariable("PM2_P98F_RPG_ACTIVE", 0);
    runtime_.setVariable("PM2_P98F_LAST_OP", 0);
    runtime_.setVariable("PM2_P98F_DISPLAY_BANK", 0);
    runtime_.setVariable("PM2_P98F_WRITE_BANK", 0);
    runtime_.setVariable("PM2_PT_PIXEL_COUNT", 0);
    runtime_.setVariable("PM2_PT_LAST_FUNCTION", 0);
    runtime_.setVariable("PM2_PT_MASK_RECORD", -1);
    runtime_.setVariable("PM2_PT_IMAGE_RECORD", -1);
    runtime_.setVariable("PM2_PT_MASK_APPLIED", 0);
    runtime_.setVariable("PM2_PT_CAPTURE_RECORD", -1);
    runtime_.setVariable("PM2_PALET_TABLE", 0);
    runtime_.setVariable("PM2_PALET_RECORD", 0);
    runtime_.setVariable("PM2_PALET_TARGET", 0);
    for (int table = 0; table < 8; ++table) {
        runtime_.setVariable(indexedName("PM2_PALET_RECORD", table), 0);
    }
    runtime_.setVariable("PM2_PIC_DRAW_TARGET", 0);
    runtime_.setVariable("PM2_PIC_COPY_DEST_VIRTUAL", 0);
    runtime_.setVariable("PM2_PIC_VIRTUAL_ACTIVE", 0);
    runtime_.setVariable("PM2_PT_LAST_ERROR", 0);
    runtime_.setStringVariable("PM2_PT_LAST_ERROR_TEXT", {});
    runtime_.setStringVariable("PM2_PT_LAST_RESOURCE", {});
    runtime_.setStringVariable("PM2_PT_SOURCE_SCRIPT", {});
    runtime_.setVariable("PM2_PT_SOURCE_LINE", 0);
    runtime_.setVariable("PM2_FRAME_NUMBER", 0);
    runtime_.setVariable("PM2_PROFILE_MODE", 0);
    runtime_.setVariable("PM2_PROFILE_ACTIVE", 0);
    runtime_.setVariable("PM2_PROFILE_PIXEL_COUNT", 0);
    runtime_.setStringVariable("PM2_PROFILE_LAST_RESOURCE", {});
    runtime_.setVariable("PM2_WWGIRL_ACTIVE", 0);
    runtime_.setVariable("PM2_WWGIRL_OPERATION", 0);
    runtime_.setVariable("PM2_WWGIRL_SHOWN_AGE", 0);
    runtime_.setVariable("PM2_WWGIRL_PIXEL_COUNT", 0);
}

void Pc98ScriptSession::recordTextEvent(ScriptTextEventKind kind,
                                        PmBasicAbiState& state,
                                        int windowType,
                                        std::string text) {
    constexpr std::size_t retainedEventLimit = 2048;
    if (textEvents_.size() == retainedEventLimit) {
        textEvents_.pop_front();
    }
    ScriptTextEvent event;
    event.kind = kind;
    event.location.script = state.sourceScript;
    event.location.line = state.sourceLine;
    event.location.column = state.sourceColumn;
    event.windowType = windowType;
    event.text = std::move(text);
    textEvents_.push_back(event);

    writeVariable(state, "PM2_TX_EVENT_COUNT",
                  readVariable(state, "PM2_TX_EVENT_COUNT") + 1);
    if (!event.text.empty()) {
        writeStringVariable(state, "PM2_TX_LAST", event.text);
        writeStringVariable(state, "PM2_TX_LAST_SOURCE_SCRIPT",
                            event.location.script);
        writeVariable(state, "PM2_TX_LAST_SOURCE_LINE",
                      static_cast<std::int32_t>(event.location.line));
    }
}

void Pc98ScriptSession::setMenuSelection(std::int32_t selection) {
    // The pending PARC(2,101) owns BX, including rejection of disabled IDs.
    menuSelection_ = selection;
}

bool Pc98ScriptSession::openMainCommandWindow(PmBasicAbiState& state) {
    if (mainCommandWindowBacking_.active) return true;
    const auto* catalog = pc98VisualCatalog_.get();
    if (catalog == nullptr || catalog->mainCommandPattern() == nullptr) {
        const auto diagnostic = catalog != nullptr
            ? catalog->mainCommandAssetDiagnostic("FXCMND.PT1")
            : std::string("PC-98 WIDCMND visual catalog is unavailable");
        writeStringVariable(state, "PM2_MAIN_COMMAND_GRAPHICS_DIAGNOSTIC",
                            diagnostic);
        return false;
    }

    const auto pageId = video_.writePage();
    const auto& source = video_.page(pageId);
    const int xPixels = Pc98MainCommandLayout::windowOrigin.xBytes * 8;
    const int y = Pc98MainCommandLayout::windowOrigin.yScanline;
    constexpr int width = Pc98MainCommandLayout::windowWidthBytes * 8;
    constexpr int height = Pc98MainCommandLayout::windowHeightScanlines;
    if (source.width < xPixels + width || source.height < y + height ||
        source.indexedPixels.size() !=
            static_cast<std::size_t>(source.width) * source.height ||
        source.alpha.size() != source.indexedPixels.size()) {
        writeStringVariable(state, "PM2_MAIN_COMMAND_GRAPHICS_DIAGNOSTIC",
                            "WIDCMND backing page is not a complete PC-98 source page");
        return false;
    }

    MainCommandWindowBacking backup;
    backup.active = true;
    backup.page = pageId;
    backup.xPixels = xPixels;
    backup.y = y;
    backup.width = width;
    backup.height = height;
    backup.pageActive = source.active;
    backup.selectedBank = source.selectedBank;
    backup.mode = source.mode;
    backup.record = source.record;
    backup.destinationXBytes = source.destinationXBytes;
    backup.destinationY = source.destinationY;
    backup.fullScreen = source.fullScreen;
    backup.resource = source.resource;
    backup.sourceScript = source.sourceScript;
    backup.sourceLine = source.sourceLine;
    backup.drawSourceScript = state.sourceScript.empty()
        ? currentProgram_ : state.sourceScript;
    backup.drawSourceLine = state.sourceLine;
    backup.pixels.resize(static_cast<std::size_t>(width) * height);
    backup.alpha.resize(backup.pixels.size());
    for (int row = 0; row < height; ++row) {
        const auto offset = static_cast<std::size_t>(y + row) * source.width +
                            static_cast<std::size_t>(xPixels);
        const auto savedOffset = static_cast<std::size_t>(row) * width;
        std::copy_n(source.indexedPixels.begin() +
                        static_cast<std::ptrdiff_t>(offset), width,
                    backup.pixels.begin() +
                        static_cast<std::ptrdiff_t>(savedOffset));
        std::copy_n(source.alpha.begin() +
                        static_cast<std::ptrdiff_t>(offset), width,
                    backup.alpha.begin() +
                        static_cast<std::ptrdiff_t>(savedOffset));
    }
    for (std::size_t index = 0; index < backup.enabled.size(); ++index) {
        backup.enabled[index] =
            readVariable(state, indexedName("PM2_MAIN_COMMAND_ENABLED", index)) != 0;
    }
    mainCommandWindowBacking_ = std::move(backup);
    selectedPatternBank_ = 22; // KOSO11/WIDCMND.ASM BANK_PATTERN
    video_.legacyWritePage().selectedBank = selectedPatternBank_;
    writeStringVariable(state, "PM2_MAIN_COMMAND_GRAPHICS_DIAGNOSTIC", {});
    if (redrawMainCommandWindow(
            readVariable(state, "PM2_MAIN_COMMAND_SELECTED"))) {
        return true;
    }
    closeMainCommandWindow();
    writeStringVariable(state, "PM2_MAIN_COMMAND_GRAPHICS_DIAGNOSTIC",
                        catalog->mainCommandAssetDiagnostic("FXCMND.PT1"));
    return false;
}

bool Pc98ScriptSession::redrawMainCommandWindow(int selection) {
    auto& backup = mainCommandWindowBacking_;
    if (!backup.active || video_.writePage() != backup.page) return false;
    const auto* catalog = pc98VisualCatalog_.get();
    if (catalog == nullptr) return false;
    const auto* panel = catalog->mainCommandPattern();
    if (panel == nullptr) return false;

    auto& target = video_.legacyWritePage();
    const auto draw = [&](const Pc98ItemIconImage* image, int xBytes, int y) {
        return image != nullptr && Pc98VideoGraph::rasterizeIcon(
            target, *image, xBytes, y, backup.drawSourceScript,
            backup.drawSourceLine) != 0U;
    };
    // WIDCMND_OPEN draws the frame and ALL_HLT_PUT only once. The
    // selected=-2 sentinel distinguishes that initial paint from CURSOLE_PUT.
    if (backup.selected == -2) {
        if (!draw(panel, Pc98MainCommandLayout::windowOrigin.xBytes,
                  Pc98MainCommandLayout::windowOrigin.yScanline)) return false;
        for (std::size_t index = 0; index < backup.enabled.size(); ++index) {
            if (backup.enabled[index]) continue;
            const auto anchor = Pc98MainCommandLayout::cursorAnchors[index];
            (void)draw(catalog->disabledCommandPattern(index == 2U),
                       Pc98MainCommandLayout::windowOrigin.xBytes + anchor.xBytes,
                       Pc98MainCommandLayout::windowOrigin.yScanline + anchor.yScanline);
        }
    }
    // CURSOLE_RESTOR restores the *live* pixels saved before the old mask,
    // not the entire window or a newly synthesized frame.
    auto& cursor = backup.cursor;
    for (int row = 0; row < cursor.height; ++row) {
        const auto offset = static_cast<std::size_t>(cursor.y + row) * target.width + cursor.xPixels;
        const auto savedOffset = static_cast<std::size_t>(row) * cursor.width;
        std::copy_n(cursor.pixels.begin() + savedOffset, cursor.width,
                    target.indexedPixels.begin() + offset);
        std::copy_n(cursor.alpha.begin() + savedOffset, cursor.width,
                    target.alpha.begin() + offset);
    }
    cursor = {};
    if (selection >= 0 && selection < static_cast<int>(backup.enabled.size()) &&
        backup.enabled[static_cast<std::size_t>(selection)]) {
        const auto index = static_cast<std::size_t>(selection);
        const auto anchor = Pc98MainCommandLayout::cursorAnchors[index];
        const int xBytes = Pc98MainCommandLayout::windowOrigin.xBytes + anchor.xBytes;
        const int y = Pc98MainCommandLayout::windowOrigin.yScanline + anchor.yScanline;
        // CURSOLE_BACK decrements X by one byte, then saves 21 or 6 bytes
        // across 31 scanlines. The right edge is clipped to the host page.
        // The original 31-line capture is retained (normal mask is 32 high).
        cursor.page = backup.page;
        cursor.xPixels = (xBytes - 1) * 8;
        cursor.y = y;
        cursor.width = std::min((index == 0U ? 21 : 6) * 8,
                                target.width - cursor.xPixels);
        cursor.height = std::min(31, target.height - y);
        cursor.pixels.resize(static_cast<std::size_t>(cursor.width) * cursor.height);
        cursor.alpha.resize(cursor.pixels.size());
        for (int row = 0; row < cursor.height; ++row) {
            const auto offset = static_cast<std::size_t>(y + row) * target.width + cursor.xPixels;
            const auto savedOffset = static_cast<std::size_t>(row) * cursor.width;
            std::copy_n(target.indexedPixels.begin() + offset, cursor.width,
                        cursor.pixels.begin() + savedOffset);
            std::copy_n(target.alpha.begin() + offset, cursor.width,
                        cursor.alpha.begin() + savedOffset);
        }
        (void)draw(catalog->commandCursorPattern(index == 0U), xBytes, y);
    }

    target.active = true;
    target.selectedBank = 22;
    target.resource = "WIDCMND/FXCMND.PT1";
    target.sourceScript = backup.drawSourceScript;
    target.sourceLine = backup.drawSourceLine;
    selectedPatternBank_ = 22;
    backup.selected = selection;
    return true;
}

void Pc98ScriptSession::closeMainCommandWindow() noexcept {
    auto& backup = mainCommandWindowBacking_;
    if (!backup.active) {
        selectedPatternBank_ = 0; // WIDAREA_RESTOR selects NORMAL_BANK
        return;
    }
    const auto displayPage = video_.displayPage();
    const auto writePage = video_.writePage();
    if (writePage != backup.page)
        video_.selectPages(displayPage, backup.page);
    auto& target = video_.legacyWritePage();
    for (int row = 0; row < backup.height; ++row) {
        const auto offset = static_cast<std::size_t>(backup.y + row) * target.width +
                            static_cast<std::size_t>(backup.xPixels);
        const auto savedOffset = static_cast<std::size_t>(row) * backup.width;
        std::copy_n(backup.pixels.begin() +
                        static_cast<std::ptrdiff_t>(savedOffset), backup.width,
                    target.indexedPixels.begin() +
                        static_cast<std::ptrdiff_t>(offset));
        std::copy_n(backup.alpha.begin() +
                        static_cast<std::ptrdiff_t>(savedOffset), backup.width,
                    target.alpha.begin() +
                        static_cast<std::ptrdiff_t>(offset));
    }
    target.active = backup.pageActive;
    target.selectedBank = 0;
    target.mode = backup.mode;
    target.record = backup.record;
    target.destinationXBytes = backup.destinationXBytes;
    target.destinationY = backup.destinationY;
    target.fullScreen = backup.fullScreen;
    target.resource = backup.resource;
    target.sourceScript = backup.sourceScript;
    target.sourceLine = backup.sourceLine;
    if (writePage != backup.page)
        video_.selectPages(displayPage, writePage);
    selectedPatternBank_ = 0; // WIDAREA_RESTOR selects NORMAL_BANK
    backup = {};
}

void Pc98ScriptSession::setMainMenuCursor(std::int32_t selection) {
    if (!mainCommandWindowBacking_.active ||
        selection == mainCommandWindowBacking_.selected) return;
    (void)redrawMainCommandWindow(selection);
}

// WIDMULT LOC_CURSOLE -> BRINK_ON/OFF -> WID_GAWA_2T/1T.
// Draw only the four source border bands; never repaint card text or icon.
void Pc98ScriptSession::setItemSelectorFocus(int selection) {
    using L = Pc98WIDMULTShopLayout;
    std::array<int,4> groups{{-1,-1,-1,-1}};
    if (selection == L::pageDownSemanticId || selection == L::pageUpSemanticId) groups[1]=selection;
    else if (selection == L::removeWeaponSemanticId || selection == L::removeArmorSemanticId) groups[2]=selection;
    else if (selection == L::cancelSemanticId) groups[3]=selection;
    else groups[0]=selection;
    updateItemSelectorFocusGroups(groups,false);
}

void Pc98ScriptSession::setItemSelectorPointerFocus(int card, int page, int function, int cancel) {
    updateItemSelectorFocusGroups({card,page,function,card >= 0 ? -1 : cancel},true);
}

void Pc98ScriptSession::updateItemSelectorFocusGroups(const std::array<int,4>& selections, bool pointer) {
    if(!lastResult_.nativeCall || !lastResult_.nativeCall->abi.yield ||
       (lastResult_.nativeCall->name!="ITEMSLCT"&&lastResult_.nativeCall->name!="ITEMST"))return;
    const int type=lastResult_.nativeCall->abi.ax;
    if(type<1||type>4||runtime_.variable("PM2_WIDMULT_PENDING")==0)return;
    const int count=runtime_.variable("ITEMID_CNT"),capacity=type==1?12:type==4?10:16;
    const int base=runtime_.variable("PAGE_CURRENT")*capacity;
    const int visible=std::clamp(count-base,0,capacity);
    const auto decode=[&](int code)->std::optional<Pc98TextWindowRect>{
        if(code>=0&&code<visible){
            const auto a=type==1?Pc98WIDMULTShopLayout::productCells.at(code):Pc98WIDMULTItemLayout::cellAt(code,count);
            return Pc98TextWindowRect{a.xBytes,a.yScanline,type==1?19:16,type==1?62:42};
        }
        const int slot=std::min(count,capacity);
        const auto at=[&](int n){return type==1?(n<12?Pc98WIDMULTShopLayout::productCells.at(n):Pc98GraphByteScanlineAnchor{40,208-62*(n-12)}):Pc98WIDMULTItemLayout::controlCellAt(n,count,item_.xBytes,item_.y);};
        if((code==-13||code==-14)&&item_.functionEnabled)return Pc98TextWindowRect{2,160+34*(-13-code),12,32};
        if(code==-10&&item_.cancelEnabled&&slot<(type==1?16:18)){const auto a=at(slot);return Pc98TextWindowRect{a.xBytes+5,a.yScanline+6,12,32};}
        if((code==-11||code==-12)&&count>capacity&&slot+(item_.cancelEnabled?1:0)<(type==1?16:18)){const auto a=at(slot+(item_.cancelEnabled?1:0));return Pc98TextWindowRect{a.xBytes+5,a.yScanline-6+34*(-11-code),12,32};}
        return std::nullopt;
    };
    const auto encode=[&](int selection){
        int focus=selection>=base && selection<base+visible ? selection-base : -1;
        if(selection==Pc98WIDMULTShopLayout::removeWeaponSemanticId)focus=-13;
        if(selection==Pc98WIDMULTShopLayout::removeArmorSemanticId)focus=-14;
        if(selection==Pc98WIDMULTShopLayout::cancelSemanticId)focus=-10;
        if(selection==Pc98WIDMULTShopLayout::pageDownSemanticId)focus=-11;
        if(selection==Pc98WIDMULTShopLayout::pageUpSemanticId)focus=-12;
        return decode(focus) ? focus : -1;
    };
    constexpr std::array<const char*,4> keys{{"PM2_WIDMULT_CARD_FOCUS","PM2_WIDMULT_PAGE_FOCUS","PM2_WIDMULT_FUNCTION_FOCUS","PM2_WIDMULT_CANCEL_FOCUS"}};
    std::array<int,4> old{{-1,-1,-1,-1}}, next{};
    if(runtime_.variable("PM2_WIDMULT_GROUPS_VALID")) {
        for(std::size_t i=0;i<keys.size();++i)old[i]=runtime_.variable(keys[i]);
    }
    Pc98VideoFrameAssets assets;
    if (pc98VisualCatalog_) {
        for (std::size_t i=0;i<4;++i)
            assets.thinCorners[i]=pc98VisualCatalog_->thinFrameCorner(i);
    }
    auto& target=video_.legacyWritePage();
    // WIDMAIN: LOC_CURSOLE, LOC_EXPSOLE, LOC_FNCSOLE, LOC_CANCEL.
    // Each group has an independent previous highlight.
    for(std::size_t i=0;i<keys.size();++i){
        next[i]=encode(selections[i]);
        if(old[i]!=next[i]){
            if(auto rect=decode(old[i]))Pc98VideoWid::drawWIDMULTFocusFrame(target,*rect,false,assets);
            if(auto rect=decode(next[i]))Pc98VideoWid::drawWIDMULTFocusFrame(target,*rect,true,assets);
        }
        runtime_.setVariable(keys[i],next[i]);
    }
    runtime_.setVariable("PM2_WIDMULT_GROUPS_VALID",1);
    runtime_.setVariable("PM2_WIDMULT_POINTER_MODE",pointer?1:0);
    // Single semantic focus is retained for controller navigation and old saves.
    const int primary=next[1]!=-1?next[1]:next[2]!=-1?next[2]:next[0]!=-1?next[0]:next[3];
    runtime_.setVariable("PM2_WIDMULT_FOCUS",primary);
}

void Pc98ScriptSession::armItemSelectorConfirmation() {
    runtime_.setVariable("PM2_WIDMULT_ARM",1);
}

void Pc98ScriptSession::setDiskSelectorFocus(int selection) {
    if(!lastResult_.nativeCall || !lastResult_.nativeCall->abi.yield || lastResult_.detail!="DSKTOOL slot selection")return;
    PmBasicAbiState abi;
    abi.sourceScript=currentProgram_;abi.sourceLine=lastResult_.nativeCall->location.line;
    abi.readVariable=[this](const std::string& k){return runtime_.variable(k);};
    abi.readStringVariable=[this](const std::string& k){return runtime_.stringVariable(k);};
    abi.writeVariable=[this](std::string k,std::int32_t v){runtime_.setVariable(std::move(k),v);};
    abi.writeStringVariable=[this](std::string k,std::string v){runtime_.setStringVariable(std::move(k),std::move(v));};
    updateDiskCursor(abi,selection);
}

std::size_t Pc98ScriptSession::updateSourceSelectorFocus(
    std::optional<Pc98ByteRect> previous,
    std::optional<Pc98ByteRect> next, bool bothPages) {
    const auto display = video_.displayPage();
    const auto write = video_.writePage();
    // Ordinary WINDOW_OPEN drew on one fixed physical page. RPG mode
    // uses both, with the current write page as the ordering reference.
    if (!bothPages && runtime_.variable("PM2_SLCT_FRAME_ACTIVE") != 0)
        video_.selectPages(display, static_cast<HardwarePage>(std::clamp(
            runtime_.variable("PM2_SLCT_FRAME_WRITE_PAGE"), 0, 1)));
    const auto changed = Pc98VideoWid::updateSelectorSelection(
        video_, previous, next, bothPages);
    video_.selectPages(display, write);
    return changed;
}

void Pc98ScriptSession::setDialogSelection(std::int32_t selection) {
    dialogSelection_ = selection;
    // All consuming native routines publish their own outputs: SLCT ->
    // ISLCT/DX, ITEMSLCT -> ISITM, DSKTOOL -> BX, FFDISK -> AX.
    // Host input is a queue, not a write to unrelated PM-BASIC registers.
}

void Pc98ScriptSession::setDialogSelectionSequence(
    std::vector<std::int32_t> selections) {
    dialogSelections_.clear();
    for (const auto selection : selections) {
        dialogSelections_.push_back(selection);
    }
}

void Pc98ScriptSession::setRetailTimerSeedsForTesting(
    std::vector<std::uint16_t> seeds) {
    retailTimerSeedsForTesting_.assign(seeds.begin(), seeds.end());
}

void Pc98ScriptSession::setRandomSamplesForTesting(
    std::vector<std::int32_t> samples) {
    if (std::any_of(samples.begin(), samples.end(), [](std::int32_t value) {
            return value < 1 || value > 200;
        })) {
        throw Error("test random samples must be within RANDAM's 1..200 range");
    }
    randomSamplesForTesting_.assign(samples.begin(), samples.end());
}

bool Pc98ScriptSession::setItemSelectorPage(int page) {
    const bool supportedSource = lastResult_.nativeCall &&
        (lastResult_.nativeCall->name == "ITEMSLCT" || lastResult_.nativeCall->name == "ITEMST");
    if (!supportedSource || !lastResult_.nativeCall ||
        !lastResult_.nativeCall->abi.yield ||
        lastResult_.nativeCall->abi.ax < 1 || lastResult_.nativeCall->abi.ax > 4) {
        return false;
    }
    const int itemCount = std::clamp(runtime_.variable("ITEMID_CNT"), 0, 256);
    const int type=lastResult_.nativeCall->abi.ax;
    const int capacity=type==1?12:type==4?10:16;
    if (lastResult_.detail == "WIDMULT selection V-SYNC wait" ||
        lastResult_.detail == "ITEMSLCT demo V-SYNC wait") return false;
    if (itemPageReleasePending_) return false;
    if (page < 0 || page >= (itemCount+capacity-1)/capacity) return false;
    const bool physicalPress = hostMouseState().physicalLeftDown;
    const int focus = runtime_.variable("PM2_WIDMULT_FOCUS");
    if (page == runtime_.variable("PAGE_CURRENT")) {
        // CHK_EXPCMD still calls MUSWAT when PAGE_UP/DOWN is a no-op.
        itemPageReleasePending_ = physicalPress && (focus == -11 || focus == -12);
        return true;
    }
    if (!physicalPress || (focus != -11 && focus != -12))
        setItemSelectorFocus(-1);
    runtime_.setVariable("PAGE_CURRENT", page);
    runtime_.setVariable("PM2_ITEM_PAGE", page);
    item_.page = page;
    PmBasicAbiState abi;
    // This is a continuation of the pending source ITEMSLCT/ITEMST,
    // not a host-generated preview. PAGE_REDRAW writes shared DATA.
    abi.callOrigin=lastResult_.nativeCall->abi.callOrigin;
    abi.sourceScript=currentProgram_;
    abi.sourceLine=lastResult_.nativeCall->location.line;
    abi.readVariable=[this](const std::string& key){return runtime_.variable(key);};
    abi.readStringVariable=[this](const std::string& key){return runtime_.stringVariable(key);};
    abi.writeVariable=[this](std::string key,std::int32_t value){runtime_.setVariable(std::move(key),value);};
    abi.writeStringVariable=[this](std::string key,std::string value){runtime_.setStringVariable(std::move(key),std::move(value));};
    // PAGE_REDRAW -> BACK_LOAD_EXP -> WIDSHOW. Restore card slots only;
    // cancel/extension buttons were drawn at WIDOPEN and are not redrawn.
    selectedPatternBank_=0;
    for(int slot=0;slot<std::min(itemCount,capacity);++slot)putLiveBackupSlot(abi,0,slot);
    drawWIDMULTPage(abi,type,itemCount,false);
    // PAGE_REDRAW replaced the cards, but did not redraw extension controls.
    // The next physical sample may highlight a new card on the new page.
    if (physicalPress && runtime_.variable("PM2_WIDMULT_GROUPS_VALID"))
        runtime_.setVariable("PM2_WIDMULT_CARD_FOCUS",-1);
    // CHK_EXPCMD_FINALE -> MUSWAT. Block another host selection until release.
    itemPageReleasePending_ = physicalPress;
    return true;
}

void Pc98ScriptSession::submitMushaInput(MushaInputFrame input) {
    pendingMushaDirectionInput_ = input;
    wwMushaAdapter_.submit_input(input);
}

void Pc98ScriptSession::clearPendingMushaInput() noexcept {
    pendingMushaDirectionInput_.reset();
    wwMushaAdapter_.clear_pending_input();
}

void Pc98ScriptSession::setHostNumericVariable(std::string name,
                                               std::int32_t value) {
    if (isTimer8Mirror(name)) {
        mushaRuntime_.setTimer8(static_cast<std::uint16_t>(value));
        for (const auto& binding : timer8Mirrors)
            runtime_.setVariable(binding.remaining, mushaRuntime_.timer8());
        return;
    }
    runtime_.setVariable(std::move(name), value);
}


bool Pc98ScriptSession::resumeHostWait(std::string_view nativeName) noexcept {
    if (!lastResult_.nativeCall ||
        !lastResult_.nativeCall->abi.yield ||
        !lastResult_.nativeCall->abi.repeatOnYield ||
        lastResult_.nativeCall->name != nativeName) {
        return false;
    }
    if (nativeName != "WAIT1" && nativeName != "WAIT2" &&
        nativeName != "MUSIC" && nativeName != "WWANIME" &&
        nativeName != "WAITU" && nativeName != "TXPAUSE" &&
        nativeName != "TXT" && nativeName != "TXA" && nativeName != "TXJP" &&
        nativeName != "TXPOINT" && nativeName != "TXGOLD" &&
        nativeName != "TXS2KETA" &&
        nativeName != "ITEMSLCT" && nativeName != "ITEMST" &&
        nativeName != "SLCT" && nativeName != "SLCTX" &&
        nativeName != "WWMUSYA" &&
        nativeName != "PARC" && nativeName != "PIC" &&
        nativeName != "EFC" && nativeName != "MUSWAT" && nativeName != "TXF" &&
        nativeName != "KEYANY" && nativeName != "KEYOFW" &&
        nativeName != "WWGIRL" &&
        nativeName != "WWTOUR" && nativeName != "PTLD" &&
        nativeName != "PTLA" && nativeName != "PTX" &&
        nativeName != "PTF" &&
        nativeName != "__PM2_TEXT_TIMER") {
        return false;
    }
    hostWaitResumeNative_ = std::string(nativeName);
    return true;
}

void Pc98ScriptSession::requestScriptSkip() noexcept {
    pc98KeyInputRequested_ = true;
}

void Pc98ScriptSession::writeVariable(PmBasicAbiState& state,
                                      const std::string& name,
                                      std::int32_t value) {
    if (!state.writeVariable) return;
    if (isTimer8Mirror(name)) {
        mushaRuntime_.setTimer8(static_cast<std::uint16_t>(value));
        for (const auto& binding : timer8Mirrors)
            state.writeVariable(binding.remaining, mushaRuntime_.timer8());
        return;
    }
    // WIDDIRSL_RD_DEMO uses TMVWAT(2), i.e. VSYNCC, not a new timer.
    if (name == "PM2_WIDDDEMO_WAIT_REMAINING")
        state.writeVariable("PM2_VSYNC_MAIN_REMAINING", static_cast<std::uint16_t>(value));
    state.writeVariable(name, value);
    // Source-owned GUI elements can remain on the display bank after the
    // original P98F selectors diverge. Record the actual page of the source
    // draw using PM-BASIC variables, so checkpoint save/restore keeps it.
    const bool rasterFlag = name.find("_SOURCE_RASTERIZED") != std::string::npos ||
                            name == "PM2_TXFACE_RASTERIZED";
    if (rasterFlag) {
        const auto maskName = "PM2_RASTER_PAGE_MASK_" + name;
        const auto previous = readVariable(state, maskName);
        const auto bit = video_.writePage() == HardwarePage::Page0 ? 1 : 2;
        state.writeVariable(maskName, value != 0 ? (previous | bit) : 0);
    }
}

std::int32_t Pc98ScriptSession::readVariable(const PmBasicAbiState& state,
                                             const std::string& name) const {
    if (isTimer8Mirror(name)) return mushaRuntime_.timer8();
    return state.readVariable ? state.readVariable(name) : 0;
}

void Pc98ScriptSession::writeStringVariable(PmBasicAbiState& state,
                                            const std::string& name,
                                            std::string value) const {
    if (state.writeStringVariable) {
        state.writeStringVariable(name, std::move(value));
    }
}

std::string Pc98ScriptSession::readStringVariable(
    const PmBasicAbiState& state, const std::string& name) const {
    return state.readStringVariable ? state.readStringVariable(name) : std::string{};
}

std::uint16_t Pc98ScriptSession::readRetailRandomSeed() {
    if (!retailTimerSeedsForTesting_.empty()) {
        const auto seed = retailTimerSeedsForTesting_.front();
        retailTimerSeedsForTesting_.pop_front();
        return seed;
    }
    // V98TMVRND reads the same VSYNCR WORD incremented by TMINT.
    return tickScheduler_.runCounter();
}

std::int32_t Pc98ScriptSession::nextRandomSample() {
    if (!randomSamplesForTesting_.empty()) {
        const auto sample = randomSamplesForTesting_.front();
        randomSamplesForTesting_.pop_front();
        return sample;
    }
    return retailRng_.next(kRetailRandomTable,
                           [this] { return readRetailRandomSeed(); });
}

// All direct RANDAM callers share the parent DATA write set, including child XRANDAM.
std::int32_t Pc98ScriptSession::sourceRandam(PmBasicAbiState& state, std::uint16_t maximum) {
    const auto call = asm98::randam(maximum,
        [this]() { return static_cast<std::uint16_t>(nextRandomSample()); });
    writeVariable(state, "IRND", call.irnd);
    if (call.writesRndold) writeVariable(state, "RNDOLD", call.rndold);
    return call.ax;
}

void Pc98ScriptSession::updateCalendar(PmBasicAbiState& state,
                                        std::int32_t operation) {
    // CLENDER(14) is PARA_CLEAR in the original dispatcher.  The VM already
    // starts with empty maps, but the explicit reset matters when a session
    // is restarted or when a future save/load path reuses the same runtime.
    if (operation == 14) {
        static constexpr std::array<const char*, 10> baseNames{
            "B_TAIRYOKU", "B_KINRYOKU", "B_CHINOH", "B_KIHIN", "B_IROKE",
            "B_MORALS", "B_SHINKOH", "B_INGYO", "B_KANJUSEI", "B_STRESS",
        };
        static constexpr std::array<const char*, 4> hiddenNames{
            "H_SENSHI", "H_MAHO", "H_SYAKOH", "H_KAJI",
        };
        static constexpr std::array<const char*, 12> technicalNames{
            "V_SENTOH", "V_KOUGEKI", "V_BOUGYO", "V_MAHOGIJUTSU",
            "V_MARYOKU", "V_KOHMARYOKU", "V_REIGI", "V_GEIJYUTSU",
            "V_WAJYUTU", "V_RYOURI", "V_SOUJISENTAKU", "V_KIDATE",
        };
        static constexpr std::array<const char*, 12> trainingNames{
            "T_SENTOH", "T_KOUGEKI", "T_BOUGYO", "T_MAHOGIJUTSU",
            "T_MARYOKU", "T_KOHMARYOKU", "T_REIGI", "T_GEIJYUTSU",
            "T_WAJYUTU", "T_RYOURI", "T_SOUJISENTAKU", "T_KIDATE",
        };
        static constexpr std::array<const char*, 12> previousNames{
            "T_BK_SENTOH", "T_BK_KOUGEKI", "T_BK_BOUGYO", "T_BK_MAHOGIJUTSU",
            "T_BK_MARYOKU", "T_BK_KOHMARYOKU", "T_BK_REIGI", "T_BK_GEIJYUTSU",
            "T_BK_WAJYUTU", "T_BK_RYOURI", "T_BK_SOUJISENTAKU", "T_BK_KIDATE",
        };
        static constexpr std::array<const char*, 4> hiddenBackupNames{
            "H_BK_SENSHI", "H_BK_MAHO", "H_BK_SYAKOH", "H_BK_KAJI",
        };
        for (const auto* name : baseNames) writeVariable(state, name, 0);
        for (const auto* name : hiddenNames) writeVariable(state, name, 0);
        for (const auto* name : technicalNames) writeVariable(state, name, 0);
        for (const auto* name : trainingNames) writeVariable(state, name, 0);
        for (const auto* name : previousNames) writeVariable(state, name, 0);
        for (const auto* name : hiddenBackupNames) writeVariable(state, name, 0);
        // PARAMETR.ASM allocates E_ETC as 114 words. The documented scripts
        // currently use 0..110, but clearing the full source block prevents
        // stale reserved/event words from leaking across a new game.
        for (std::int32_t index = 0; index < 114; ++index) {
            writeVariable(state, "E_ETC[" + std::to_string(index) + "]", 0);
        }
        for (std::int32_t index = 0; index < 32; ++index) {
            writeVariable(state, "RUN_ARBEIT[" + std::to_string(index) + "]", 0);
        }
        for (std::int32_t index = 0; index < 11; ++index) {
            writeVariable(state, "RUN_KITAERU[" + std::to_string(index) + "]", 0);
        }
        for (const auto* group : {"RUN_BACANCE", "RUN_TALK", "RUN_MUSYA",
                                  "RUN_SYUKAKUSAI"}) {
            // PARAMETR.ASM declares RUN_BACANCE as three WORDs, immediately
            // followed by RUN_SYUKAKUSAI. Later vacation references to
            // RUN_BACANCE[3..5] alias the first three harvest WORDs, which are
            // cleared below through their declared RUN_SYUKAKUSAI extent.
            const auto count = std::string(group) == "RUN_BACANCE" ? 3 :
                               (std::string(group) == "RUN_TALK" ? 4 : 5);
            for (std::int32_t index = 0; index < count; ++index) {
                writeVariable(state, std::string(group) + "[" +
                                           std::to_string(index) + "]",
                              0);
            }
        }
        for (std::int32_t index = 0; index < 6; ++index) {
            writeVariable(state, "RUN_MACHI[" + std::to_string(index) + "]", 0);
        }
        for (std::int32_t index = 0; index < 5; ++index) {
            writeVariable(state, "RUN_KENKOH[" + std::to_string(index) + "]", 0);
        }
        for (std::int32_t index = 0; index < 4; ++index) {
            writeVariable(state, "RUN_SYUGOSEI[" + std::to_string(index) + "]", 0);
        }
        for (std::int32_t index = 0; index < 16; ++index) {
            writeVariable(state, "GRA_ARBEIT[" + std::to_string(index) + "]", 0);
        }
        for (std::int32_t index = 0; index < 10; ++index) {
            writeVariable(state, "RUN_OSHIRO[" + std::to_string(index) + "]", 0);
        }
        for (std::int32_t index = 0; index < 12; ++index) {
            writeVariable(state, "S_JINMYAKU[" + std::to_string(index) + "]", 0);
        }
        for (std::int32_t index = 0; index < 60; ++index) {
            writeVariable(state, "RUN_MONTH[" + std::to_string(index) + "]", 0);
        }
        for (const auto* name : {"V_KOGK_KIN", "GOLD_GIRL",
                                 "P_BLOOD", "P_BLOOD[1]", "P_NENREI", "P_NENREI[1]",
                                 "P_BORTHDAY", "P_BORTHDAY[1]", "P_BORTHMONTH",
                                 "P_BORTHMONTH[1]", "P_BORTHYEAR", "P_BORTHYEAR[1]",
                                 "P_SHIKYU", "P_SHIKYU[1]", "P_SYUGOSEI",
                                 "P_SYUGOSEI[1]", "P_SHINCHO", "P_TAIJYU",
                                 "P_BUST", "P_WAIST", "P_HIP", "S_BYOUKI",
                                 "S_HIKOUKA", "FLAG_BYOUKI", "FLAG_HIKOUKA",
                                 "FLAG_RENAI", "FLAG_KENKO", "GIRL_BODY",
                                 "GIRL_FACE", "GIRL_BREAST", "GIRL_DAMEG",
                                 "URA_BREAST_TYPE", "URA_HIP_TYPE", "URA_PRINCE",
                                 "URA_FATHER", "URA_STEWARD", "URA_MOTHER_LOVE",
                                 "URA_KILL_MONSTR", "W_HP_MAX", "W_MP_MAX", "W_HP",
                                 "W_MP", "W_SENI", "E_RIVAL", "E_KAISIN", "E_KEN",
                                 "E_COOL", "E_HOT", "E_COLX", "E_HOTX", "E_SEIREI",
                                 "E_UNICOON", "E_DEVIL", "E_BENUS", "E_CAT",
                                 "E_MERMAID", "E_PROPOSAL", "E_COOK_WIN", "E_EAT_EGG",
                                 "E_MAX_MP", "E_RWAY", "E_EV_SKIP", "ITEM_MAX",
                                 "DRESS_NUM", "DRESS_ICON", "DRESS_GOLD",
                                 "EQUIP_ICON", "EQUIP_GOLD", "ARMS_ICON",
                                 "ARMS_GOLD", "ROOM_PIC", "VAL_YEAR", "VAL_MONTH",
                                 "VAL_WEEK", "VAL_DAY", "VAL_A_DAY", "VAL_M_END",
                                 "TM_SEASON", "FLG_SHOGATSU", "FLG_URUBI",
                                 "FLG_CHRISTMAS_EVE", "FLG_G_BORTH", "FLG_M_BORTH",
                                 "FLG_HOLIDAY", "FLG_SYUKAKU"}) {
            writeVariable(state, name, 0);
        }
        for (std::int32_t index = 0; index < 14; ++index) {
            writeVariable(state, "FLG_TAKARA[" + std::to_string(index) + "]", 0);
        }
        writeVariable(state, "ROOM_PIC", 5);
        for (std::int32_t index = 0; index < 50; ++index) {
            const auto suffix = '[' + std::to_string(index) + ']';
            writeVariable(state, "ITEM_ICON" + suffix, 0);
            writeVariable(state, "ITEM_GOLD" + suffix, 0);
            writeVariable(state, "ITEM_ATTR" + suffix, 0);
        }
        // PARAMETR.ASM:1307–1351 STRS_CLEAR targets fixed DATA labels,
        // not mutable pointer WORDs. INMSTR/IKKSTR/IHPSTR clear one record.
        // Offsets are virtual DATA as registered by registerPc98CoreSourceGlobals.
        constexpr std::pair<std::uint16_t, std::uint16_t> buffers[] = {
            {0x8000, 32}, {0x8020, 32}, {0x8060, 32}, {0x8080, 32},
            {0xa000, 16}, {0xa020, 64}, {0xa080, 18},
            {0x8400, 16}, {0x8800, 64}, {0x9500, 18},
            {0xa100, 16}, {0xa120, 64}, {0xa180, 18},
            {0xa200, 16}, {0xa220, 64}, {0xa280, 18},
            {kPc98HealthCareBufferAddress, kPc98HealthCareBufferCapacity},
        };
        if (!state.writeGuestByte) throw Error("PARA_CLEAR: guest DATA unavailable");
        for (const auto& [address, length] : buffers) {
            for (std::uint16_t i = 0; i < length; ++i)
                state.writeGuestByte(static_cast<std::uint16_t>(address + i), 0);
            if (state.refreshGuestStringMirror) state.refreshGuestStringMirror(address);
        }
        // Schedule fields, selector results and REG_SI are outside the
        // cleared blocks. CLENDER(14) publishes no register results.
        return;
    }

    auto year = readVariable(state, "VAL_YEAR");
    auto month = readVariable(state, "VAL_MONTH");
    auto day = readVariable(state, "VAL_DAY");
    // Valid source dates are initialized by NAMEIN/PM-BASIC. Do not fabricate
    // a start date here. Invalid inputs to the calendar table are not modeled.
    if (year < 1 || month < 1 || month > 12 || day < 1 || day > 31) {
        if (operation == 3 || operation == 4 ||
            operation == 6 || operation == 8 || operation == 11)
            throw Error("CLENDER: invalid source calendar date");
    }

    // WIDCLEN_NXT_E/NOW_E read VAL_WEEK, rather than recomputing it.
    const auto currentWeekday = readVariable(state, "VAL_WEEK");
    const auto endDay = monthDays(year, month);

    if (operation == 3) {
        // WIDCLEN_UDATE/UPDATE_SET advances exactly one calendar day.  The
        // original table has no leap-day exception beyond the leap-year
        // February length handled by monthDays().
        ++day;
        const auto limit = monthDays(year, month);
        if (day > limit) {
            day = 1;
            ++month;
            if (month > 12) {
                month = 1;
                ++year;
            }
        }
    }

    const auto refreshCalendarDerived = [this, &state, &year, &month, &day, operation]() {
        const auto derivedWeekday = weekday(year, month, day);
        const auto derivedEndDay = monthDays(year, month);
        const auto ordinal = dayOfYear(year, month, day);
        const auto leap = monthDays(year, 2) == 29;
        const auto winterEnd = leap ? 60 : 59;
        const auto springEnd = leap ? 152 : 151;
        const auto summerEnd = leap ? 244 : 243;
        const auto autumnEnd = leap ? 335 : 334;
        auto season = 4;
        if (ordinal <= winterEnd) {
            season = 4;
        } else if (ordinal <= springEnd) {
            season = 1;
        } else if (ordinal <= summerEnd) {
            season = 2;
        } else if (ordinal <= autumnEnd) {
            season = 3;
        }

        writeVariable(state, "VAL_YEAR", year);
        writeVariable(state, "VAL_MONTH", month);
        writeVariable(state, "VAL_DAY", day);
        writeVariable(state, "VAL_WEEK", derivedWeekday);
        writeVariable(state, "VAL_A_DAY", ordinal);
        // UPDATE_SET writes VAL_M_END; SETUP/SETUP_INI do not.
        if (operation == 3) writeVariable(state, "VAL_M_END", derivedEndDay);
        writeVariable(state, "TM_SEASON", season);

        // CHK_SEASON clears and recomputes these flags on every CLENDER(3)
        // and CLENDER(6/8) call.
        writeVariable(state, "FLG_SHOGATSU", month == 1 && day == 1 ? 1 : 0);
        writeVariable(state, "FLG_URUBI", month == 2 && day == 29 ? 1 : 0);
        writeVariable(state, "FLG_CHRISTMAS_EVE", month == 12 && day == 24 ? 1 : 0);
        writeVariable(state, "FLG_HOLIDAY",
                      derivedWeekday == 0 || (month == 12 && day == 24) ||
                          (month == 1 && day == 1) ? 1 : 0);
        writeVariable(state, "FLG_SYUKAKU", month == 9 && day >= 21 ? 1 : 0);
        writeVariable(state, "FLG_G_BORTH", 0);
        writeVariable(state, "FLG_M_BORTH", 0);
    };

    // CLENDER(6) is a visual/calendar setup call, but its source also runs
    // WEEK_CHK and CHK_SEASON.  Recompute derived date state without moving
    // the date for both setup and the actual daily update.
    if (operation == 3 || operation == 6 || operation == 8) {
        refreshCalendarDerived();
    }

    if (operation == 3) {
        // CLENDER(3) also refreshes both profile ages after WIDCLEN_UDATE.
        writeVariable(state, "P_NENREI",
                      ageAt(year, month, day,
                            readVariable(state, "P_BORTHYEAR"),
                            readVariable(state, "P_BORTHMONTH"),
                            readVariable(state, "P_BORTHDAY")));
        writeVariable(state, "P_NENREI[1]",
                      ageAt(year, month, day,
                            readVariable(state, "P_BORTHYEAR[1]"),
                            readVariable(state, "P_BORTHMONTH[1]"),
                            readVariable(state, "P_BORTHDAY[1]")));
        // BBCTOOL3 CLENDER_03F calculates both ages after DAILY_CHECK,
        // leaving the second person's birth date in the shared words.
        writeVariable(state, "BORTH_YEAR", readVariable(state, "P_BORTHYEAR[1]"));
        writeVariable(state, "BORTH_MONTH", readVariable(state, "P_BORTHMONTH[1]"));
        writeVariable(state, "BORTH_DAY", readVariable(state, "P_BORTHDAY[1]"));
        if (month == readVariable(state, "P_BORTHMONTH") &&
            day == readVariable(state, "P_BORTHDAY")) {
            writeVariable(state, "FLG_G_BORTH", 1);
            writeVariable(state, "B_IROKE",
                          readVariable(state, "B_IROKE") +
                              readVariable(state, "E_ETC[40]"));
        }
        // Recovered DAILY_CHECK compares guardian month with P_BORTHDAY[2]
        // and day with P_BORTHMONTH[2]. Preserve that source behavior.
        if (month == readVariable(state, "P_BORTHDAY[1]") &&
            day == readVariable(state, "P_BORTHMONTH[1]")) {
            writeVariable(state, "FLG_M_BORTH", 1);
        }
    }

    const auto calculateEvaluation = [this, &state]() {
        const auto update = [this, &state](const char* destination,
                                           const char* first,
                                           const char* second,
                                           const char* third,
                                           const char* previous) {
            const auto now = readVariable(state, first) + readVariable(state, second) +
                             readVariable(state, third);
            const auto old = readVariable(state, previous);
            const auto result = static_cast<std::int16_t>(static_cast<std::uint16_t>(
                readVariable(state, destination) + now - old));
            writeVariable(state, previous, static_cast<std::int16_t>(static_cast<std::uint16_t>(now)));
            writeVariable(state, destination, std::clamp<int>(result, 0, 999));
        };
        update("H_SENSHI", "V_SENTOH", "V_KOUGEKI", "V_BOUGYO", "H_BK_SENSHI");
        update("H_MAHO", "V_MAHOGIJUTSU", "V_MARYOKU", "V_KOHMARYOKU",
               "H_BK_MAHO");
        update("H_SYAKOH", "V_REIGI", "V_GEIJYUTSU", "V_WAJYUTU", "H_BK_SYAKOH");
        update("H_KAJI", "V_RYOURI", "V_SOUJISENTAKU", "V_KIDATE", "H_BK_KAJI");
    };
    const auto clampBaseParameters = [this, &state]() {
        for (const auto* name : {"B_TAIRYOKU", "B_KINRYOKU", "B_CHINOH", "B_KIHIN",
                                 "B_IROKE", "B_MORALS", "B_SHINKOH", "B_INGYO",
                                 "B_KANJUSEI", "B_STRESS"}) {
            writeVariable(state, name, std::clamp(readVariable(state, name), 0, 999));
        }
    };
    const auto word = [](std::int32_t value) {
        return pc98SignedWordProjection(static_cast<std::uint16_t>(value));
    };
    const auto subtractUnsignedFloor = [](std::int32_t value, std::uint16_t amount) {
        const auto raw = static_cast<std::uint16_t>(value);
        return pc98SignedWordProjection(raw >= amount ? static_cast<std::uint16_t>(raw - amount) : 0U);
    };
    const auto calculateBody = [this, &state, &word]() {
        // CHK_BODY: unsigned P1X100, low WORD IMUL and signed CMP/JL.
        const auto staturePart = (static_cast<std::uint16_t>(readVariable(state, "P_SHINCHO")) * 95) / 100 - 10500;
        const auto threshold = word(staturePart + (18 - word(readVariable(state, "P_NENREI"))) * 100);
        writeVariable(state, "GIRL_BODY",
                      word(readVariable(state, "P_TAIJYU")) >= threshold ? 2 : 1);
    };
    const auto calculateBreast = [this, &state]() {
        writeVariable(state, "GIRL_BREAST",
                      readVariable(state, "URA_BREAST_TYPE") > 2 ? 1 : 0);
    };

    // PCALC_M_BORN calls the same RANDAM.ASM as the script wrapper. Its
    // calls update IRND and RNDOLD, but not the PM-BASIC REG_AX register.
    const auto randomRange = [this, &state](std::int32_t maximum) {
        return sourceRandam(state, static_cast<std::uint16_t>(maximum));
    };

    const auto sourceChkMaxPara = [this, &state, &word](std::uint16_t incomingAx) {
        static constexpr std::array<const char*, 9> names{
            "B_TAIRYOKU", "B_KINRYOKU", "B_CHINOH", "B_KIHIN", "B_IROKE",
            "B_MORALS", "B_SHINKOH", "B_INGYO", "B_KANJUSEI",
        };
        auto selected = std::uint16_t{1};
        auto value = word(readVariable(state, names[0]));
        // Deliberate version choice: Japanese DOS/V retail PM2.EXE file
        // offset 0x9636 uses JGE (7D 06) for all eight comparisons. Windows
        // seg127_0D92 and Refine sub_0046B7D0 confirm the maximum/first-tie rule.
        // PC-98 retail PM2.EXE 0x91C6 and PARACALC.ASM CHK_MAXPARA use JL
        // (7C 06), selecting the minimum/last-tie instead. Preserve that
        // original alternative below, disabled per the chosen DOS/V policy.
        // The surrounding PC-98 ABI still preserves AH (MOV AL,index).
        for (std::size_t index = 1; index < names.size(); ++index) {
            const auto candidate = word(readVariable(state, names[index]));
            // if (candidate <= value) { // PC-98 retail: minimum, last tie
            if (candidate > value) {     // DOS/V retail: maximum, first tie
                value = candidate;
                selected = static_cast<std::uint16_t>(index + 1);
            }
        }
        return std::pair<std::int32_t, std::int32_t>{(incomingAx & 0xff00U) | selected, value};
    };

    // PCALC_M_BORN is the source-owned physical/status update called by
    // CLENDER(7). Leaving it as a no-op changes body/face flags and therefore
    // later event conditions even when the calendar and schedule are right.
    const auto calculateMaturity = [this, &state, &randomRange, &calculateBreast,
                                    &calculateBody, &sourceChkMaxPara, &word, &subtractUnsignedFloor]() {
        calculateBreast();

        const auto age = static_cast<std::uint16_t>(readVariable(state, "P_NENREI"));
        auto stature = readVariable(state, "P_SHINCHO");
        stature += age < 16 ? randomRange(3) + 13 : randomRange(5) + 2;
        stature = word(stature);
        writeVariable(state, "P_SHINCHO", stature);

        auto weight = readVariable(state, "P_TAIJYU");
        switch (readVariable(state, "FLAG_KENKO")) {
        case 0:
            weight += age < 16 ? randomRange(4) + 18 : randomRange(4) + 4;
            break;
        case 1:
            writeVariable(state, "B_TAIRYOKU",
                          readVariable(state, "B_TAIRYOKU") + 10);
            weight += age < 16 ? randomRange(8) + 27 : randomRange(6) + 14;
            break;
        case 2:
            writeVariable(state, "B_TAIRYOKU",
                          subtractUnsignedFloor(readVariable(state, "B_TAIRYOKU"), 5));
            weight += age < 16 ? randomRange(6) + 9 : randomRange(5);
            break;
        case 3:
            writeVariable(state, "B_TAIRYOKU",
                          subtractUnsignedFloor(readVariable(state, "B_TAIRYOKU"), 20));
            weight -= age < 16 ? randomRange(61) - 1 : randomRange(51) + 49;
            break;
        default:
            // Unknown modes fall through to the common weight clamp in the
            // original dispatch; they do not apply a guessed adjustment.
            break;
        }
        writeVariable(state, "P_TAIJYU", std::clamp(word(weight), 2500, 8000));

        const auto breastType = readVariable(state, "URA_BREAST_TYPE");
        const auto breastMaximum = breastType == 1 ? 17 : (breastType == 2 ? 11 : 29);
        const auto breastOffset = breastType == 1 ? 3 : (breastType == 2 ? 9 : 11);
        writeVariable(state, "P_BUST",
                      readVariable(state, "P_BUST") +
                          randomRange(breastMaximum) + breastOffset);

        const auto waistNumerator = static_cast<std::int64_t>(static_cast<std::uint16_t>(stature)) * 3 +
                                    25000 +
                                    static_cast<std::int64_t>(
                                        readVariable(state, "P_TAIJYU")) * 10;
        writeVariable(state, "P_WAIST",
                      static_cast<std::int32_t>(waistNumerator / 20));

        const auto hipType = readVariable(state, "URA_HIP_TYPE");
        const auto hipMaximum = hipType == 1 ? 7 : 9;
        const auto hipOffset = hipType == 1 ? 5 : (hipType == 2 ? 8 : 19);
        writeVariable(state, "P_HIP",
                      readVariable(state, "P_HIP") + randomRange(hipMaximum) +
                          hipOffset);

        switch (readVariable(state, "P_BLOOD")) {
        case 0:
            writeVariable(state, "B_MORALS", readVariable(state, "B_MORALS") + 3);
            writeVariable(state, "B_STRESS", readVariable(state, "B_STRESS") + 2);
            break;
        case 1:
            writeVariable(state, "B_STRESS",
                          std::max<std::int32_t>(
                              0, word(readVariable(state, "B_STRESS") - 2)));
            break;
        case 2:
            break;
        default:
            writeVariable(state, "B_KANJUSEI",
                          readVariable(state, "B_KANJUSEI") + 2);
            break;
        }

        writeVariable(state, "FLAG_BYOUKI", 0);
        writeVariable(state, "FLAG_HIKOUKA", 0);
        writeVariable(state, "GIRL_DAMEG", 0);
        writeVariable(state, "GIRL_FACE", 1);

        const auto illnessRate = std::clamp(
            word(readVariable(state, "B_STRESS") - readVariable(state, "B_TAIRYOKU")),
            0, 100);
        writeVariable(state, "S_BYOUKI", illnessRate);
        const auto maxMoralsFaith = std::max(word(readVariable(state, "B_MORALS")),
                                             word(readVariable(state, "B_SHINKOH")));
        const auto runawayRate = std::clamp(
            word(readVariable(state, "B_STRESS") - maxMoralsFaith), 0, 100);
        writeVariable(state, "S_HIKOUKA", runawayRate);
        if (illnessRate >= 10) {
            writeVariable(state, "FLAG_BYOUKI", 1);
        }
        if (illnessRate >= 90) {
            writeVariable(state, "GIRL_DAMEG", 1);
        }
        if (readVariable(state, "GIRL_DAMEG") != 1 && runawayRate >= 10) {
            writeVariable(state, "FLAG_HIKOUKA", 1);
        }

        if (readVariable(state, "FLAG_BYOUKI") != 0 &&
            (readVariable(state, "FLAG_HIKOUKA") == 0 ||
             runawayRate < illnessRate)) {
            writeVariable(state, "GIRL_FACE", 3);
        } else if (readVariable(state, "FLAG_HIKOUKA") != 0) {
            writeVariable(state, "GIRL_FACE", 2);
        } else {
            const auto [maximumIndex, maximumValue] = sourceChkMaxPara(static_cast<std::uint16_t>(runawayRate));
            if (maximumIndex == 5 && maximumValue >= 100 && illnessRate < 30 &&
                runawayRate < 30) {
                writeVariable(state, "GIRL_FACE", 5);
            } else if (readVariable(state, "B_STRESS") == 0) {
                writeVariable(state, "GIRL_FACE", 4);
            }
        }

        // CHK_RENAI: PCALC_MONTH returns a WORD, compared with unsigned JB.
        // Use the selected DOS/V comparison policy, retaining the PC-98 AH ABI.
        if (readVariable(state, "FLAG_RENAI") != 0) {
            const auto startYear = readVariable(state, "E_ETC[76]");
            const auto startMonth = readVariable(state, "E_ETC[77]");
            const auto elapsedMonths = static_cast<std::uint16_t>(
                (readVariable(state, "VAL_YEAR") * 12 +
                 readVariable(state, "VAL_MONTH") - 1) -
                (startYear * 12 + startMonth - 1));
            const auto [maximumIndex, unusedMaximum] = sourceChkMaxPara(elapsedMonths);
            (void)unusedMaximum;
            if (elapsedMonths >= 3 &&
                (maximumIndex != 5 || readVariable(state, "URA_FATHER") >= 60)) {
                writeVariable(state, "FLAG_RENAI", 0);
            }
        }
        if (readVariable(state, "FLAG_RENAI") != 0) {
            for (const auto* relation : {"URA_PRINCE", "URA_FATHER", "URA_STEWARD"}) {
                writeVariable(state, relation,
                              subtractUnsignedFloor(readVariable(state, relation), 2));
            }
        }

        calculateBody();
        if (readVariable(state, "GIRL_BODY") == 2) {
            writeVariable(state, "B_IROKE",
                          subtractUnsignedFloor(readVariable(state, "B_IROKE"), 2));
        }
    };

    if (operation == 3) {
        // PCALC_DAYS is part of WIDCLEN_UDATE: update hidden evaluations and
        // clamp the nine base parameters after every activity day.
        calculateEvaluation();
        clampBaseParameters();
    } else if (operation == 8) {
        // WIDCLEN_SETUP_INI -> PCALC_SRTDAT.
        calculateBreast();
        calculateBody();
        calculateEvaluation();
    } else if (operation == 9) {
        // PCALC_CHKDAT.
        calculateEvaluation();
        clampBaseParameters();
    } else if (operation == 10) {
        // PCALC_CHK_BODY.
        calculateBreast();
        calculateBody();
    } else if (operation == 7) {
        // CLENDER_07FSUB backs up the visible profile, applies
        // PCALC_M_BORN, then returns a small change code in BX for the caller.
        const auto oldBody = readVariable(state, "GIRL_BODY");
        const auto oldFace = readVariable(state, "GIRL_FACE");
        const auto oldDameg = readVariable(state, "GIRL_DAMEG");
        writeVariable(state, "BAK_GIRL_BODY", oldBody);
        writeVariable(state, "BAK_GIRL_FACE", oldFace);
        writeVariable(state, "BAK_GIRL_DAMEG", oldDameg);
        calculateMaturity();

        if (oldDameg != readVariable(state, "GIRL_DAMEG")) {
            state.bx = readVariable(state, "GIRL_DAMEG") == 1 ? 3 : 2;
        } else if (readVariable(state, "GIRL_DAMEG") == 1) {
            state.bx = 0;
        } else if (oldBody != readVariable(state, "GIRL_BODY")) {
            state.bx = 1;
        } else if (oldFace != readVariable(state, "GIRL_FACE")) {
            state.bx = 4;
        } else {
            state.bx = 0;
        }
    }

    if (operation == 4) {
        auto nextYear = year;
        auto nextMonth = month + 1;
        if (nextMonth > 12) {
            nextMonth = 1;
            ++nextYear;
        }
        state.ax = nextYear;
        state.bx = nextMonth;
        // MATSUJITSU calls URUU_CHK, which reloads VAL_YEAR and
        // ignores the requested year in CX (WIDCLEND.ASM:393–410,630–665).
        state.cx = monthDays(year, nextMonth);
        state.dx = static_cast<std::uint16_t>(currentWeekday + 1) <= 6U ? currentWeekday + 1 : 0;
        // WIDCLEN_NXT_E writes the shared next-month words before REG_*.
        writeVariable(state, "NEXT_M_YEAR", state.ax);
        writeVariable(state, "NEXT_M_MONTH", state.bx);
        writeVariable(state, "NEXT_M_ENDDAY", state.cx);
        writeVariable(state, "NEXT_M_SWEEK", state.dx);
    } else if (operation == 5) {
        writeVariable(state, "BORTH_YEAR", state.bx);
        writeVariable(state, "BORTH_MONTH", state.cx);
        writeVariable(state, "BORTH_DAY", state.dx);
        state.dx = ageAt(year, month, day, state.bx, state.cx, state.dx);
    } else if (operation == 11) {
        auto nextDay = day + 1;
        if (nextDay > endDay) {
            nextDay = 1;
        }
        state.ax = endDay;
        state.bx = nextDay;
        state.cx = static_cast<std::uint16_t>(currentWeekday + 1) <= 6U ? currentWeekday + 1 : 0;
        state.dx = specialCalendarDay(state, month, day);
    } else if (operation == 12 || operation == 13) {
        // PCALC_10DAYS calls PCALC_KOUGEKI, which calls PCALC_V_UPER; the latter
        // is also exposed directly as CLENDER(13).  These are process-wide
        // PM-BASIC variables, so the host keeps the original names instead of
        // translating them into a separate modern stat model.
        if (operation == 12) {
            auto training = static_cast<std::int32_t>(static_cast<std::int16_t>(
                static_cast<std::uint16_t>(readVariable(state, "T_KOUGEKI") -
                                           readVariable(state, "V_KOGK_KIN"))));
            training = std::max<std::int32_t>(0, training);
            const auto combatGain = static_cast<std::uint16_t>(readVariable(state, "B_KINRYOKU")) / 10;
            writeVariable(state, "V_KOGK_KIN", combatGain);
            writeVariable(state, "T_KOUGEKI", training + combatGain);
        }
        const auto valueUp = [this, &state](const char* destination,
                                             const char* current,
                                             const char* previous) {
            const auto now = std::clamp(readVariable(state, current), 0, 100);
            const auto old = readVariable(state, previous);
            writeVariable(state, current, now);
            writeVariable(state, previous, now);
            writeVariable(state, destination,
                          readVariable(state, destination) + now - old);
        };
        valueUp("V_SENTOH", "T_SENTOH", "T_BK_SENTOH");
        valueUp("V_KOUGEKI", "T_KOUGEKI", "T_BK_KOUGEKI");
        valueUp("V_BOUGYO", "T_BOUGYO", "T_BK_BOUGYO");
        valueUp("V_MAHOGIJUTSU", "T_MAHOGIJUTSU", "T_BK_MAHOGIJUTSU");
        valueUp("V_MARYOKU", "T_MARYOKU", "T_BK_MARYOKU");
        valueUp("V_KOHMARYOKU", "T_KOHMARYOKU", "T_BK_KOHMARYOKU");
        valueUp("V_REIGI", "T_REIGI", "T_BK_REIGI");
        valueUp("V_GEIJYUTSU", "T_GEIJYUTSU", "T_BK_GEIJYUTSU");
        valueUp("V_WAJYUTU", "T_WAJYUTU", "T_BK_WAJYUTU");
        valueUp("V_RYOURI", "T_RYOURI", "T_BK_RYOURI");
        valueUp("V_SOUJISENTAKU", "T_SOUJISENTAKU", "T_BK_SOUJISENTAKU");
        valueUp("V_KIDATE", "T_KIDATE", "T_BK_KIDATE");
    }
}

RetailCoreState Pc98ScriptSession::snapshot() const {
    RetailCoreState result;
    result.video = video_.snapshot();
    // NP2kai's display GDC bank and CPU VRAM bank are independent. Source
    // ownership follows the page actually painted (or copied), never their
    // current selector equality. Old save files without provenance retain the
    // former selector heuristic until their next source draw.
    const bool sourcePixelsOnDisplayPage =
        result.video.displayPage == result.video.writePage;
    const auto sourceOnDisplayPage = [this, &result, sourcePixelsOnDisplayPage](
                                         const std::string& key) {
        if (runtime_.variable(key) == 0) return false;
        const auto& vars = runtime_.numericVariables();
        const auto found = vars.find("PM2_RASTER_PAGE_MASK_" + key);
        if (found == vars.end()) return sourcePixelsOnDisplayPage;
        const auto displayBit = result.video.displayPage == HardwarePage::Page0 ? 1 : 2;
        return (found->second & displayBit) != 0;
    };
    const auto value = [this](const std::string& name) {
        return runtime_.variable(name);
    };

    result.daughterName = runtime_.stringVariable("NAME_FIRST");
    result.familyName = runtime_.stringVariable("NAME_FAMILY");
    result.year = value("VAL_YEAR");
    result.month = value("VAL_MONTH");
    result.day = value("VAL_DAY");
    result.weekday = value("VAL_WEEK");
    result.dayOfYear = value("VAL_A_DAY");
    result.monthEnd = value("VAL_M_END");
    result.season = value("TM_SEASON");
    result.specialDay = value("NOW_MONTH_ATR");
    result.age = value("P_NENREI");
    result.gold = value("GOLD_GIRL");
    result.stature = value("P_SHINCHO");
    result.weight = value("P_TAIJYU");
    result.bust = value("P_BUST");
    result.waist = value("P_WAIST");
    result.hip = value("P_HIP");
    result.bloodType = value("P_BLOOD");

    static constexpr std::array<const char*, 9> baseNames{
        "B_TAIRYOKU", "B_KINRYOKU", "B_CHINOH", "B_KIHIN", "B_IROKE",
        "B_MORALS", "B_SHINKOH", "B_INGYO", "B_KANJUSEI",
    };
    for (std::size_t index = 0; index < baseNames.size(); ++index) {
        result.baseParameters[index] = value(baseNames[index]);
    }
    result.stress = value("B_STRESS");

    static constexpr std::array<const char*, 4> hiddenNames{
        "H_SENSHI", "H_MAHO", "H_SYAKOH", "H_KAJI",
    };
    for (std::size_t index = 0; index < hiddenNames.size(); ++index) {
        result.hiddenRatings[index] = value(hiddenNames[index]);
    }

    static constexpr std::array<const char*, 12> technicalNames{
        "V_SENTOH", "V_KOUGEKI", "V_BOUGYO", "V_MAHOGIJUTSU",
        "V_MARYOKU", "V_KOHMARYOKU", "V_REIGI", "V_GEIJYUTSU",
        "V_WAJYUTU", "V_RYOURI", "V_SOUJISENTAKU", "V_KIDATE",
    };
    static constexpr std::array<const char*, 12> trainingNames{
        "T_SENTOH", "T_KOUGEKI", "T_BOUGYO", "T_MAHOGIJUTSU",
        "T_MARYOKU", "T_KOHMARYOKU", "T_REIGI", "T_GEIJYUTSU",
        "T_WAJYUTU", "T_RYOURI", "T_SOUJISENTAKU", "T_KIDATE",
    };
    static constexpr std::array<const char*, 12> previousNames{
        "T_BK_SENTOH", "T_BK_KOUGEKI", "T_BK_BOUGYO", "T_BK_MAHOGIJUTSU",
        "T_BK_MARYOKU", "T_BK_KOHMARYOKU", "T_BK_REIGI", "T_BK_GEIJYUTSU",
        "T_BK_WAJYUTU", "T_BK_RYOURI", "T_BK_SOUJISENTAKU", "T_BK_KIDATE",
    };
    for (std::size_t index = 0; index < technicalNames.size(); ++index) {
        result.technicalParameters[index] = value(technicalNames[index]);
        result.trainingValues[index] = value(trainingNames[index]);
        result.trainingPrevious[index] = value(previousNames[index]);
    }

    // PARAMETR.ASM backs four schedule tables with three WORDs each.  The
    // host presentation keeps two spare slots, which have no source cells.
    for (std::size_t index = 0; index < 3U; ++index) {
        const auto suffix = '[' + std::to_string(index) + ']';
        result.scheduleSections[index] = value("SCHED_SECTION" + suffix);
        result.scheduleWorks[index] = value("SCHED_WORKS" + suffix);
        result.scheduleStartDays[index] = value("SCH_STARTDAY" + suffix);
        result.scheduleEndDays[index] = value("SCH_ENDDAY" + suffix);
    }
    result.scheduleCount = value("SCH_COUNT");
    result.scheduleNow = value("SCH_NOW");
    result.scheduleLine = value("SCHD_LINE");
    result.currentSection = value("S_SECTION");
    result.currentWork = value("S_WORKS");
    result.schedule.active = value("PM2_SCHD_ACTIVE") != 0;
    result.schedule.startDay = value("PM2_SCHD_START_DAY");
    result.schedule.startWeek = value("PM2_SCHD_START_WEEK");
    result.schedule.endDay = value("PM2_SCHD_END_DAY");
    result.schedule.month = value("PM2_SCHD_MONTH");
    result.schedule.year = value("PM2_SCHD_YEAR");
    const auto iconCount = std::clamp(value("PM2_SCHD_ICON_COUNT"), 0, 64);
    result.schedule.icons.reserve(static_cast<std::size_t>(iconCount));
    for (int index = 0; index < iconCount; ++index) {
        const auto suffix = '[' + std::to_string(index) + ']';
        result.schedule.icons.push_back(RetailScheduleIconState{
            value("PM2_SCHD_ICON_FIRST" + suffix),
            value("PM2_SCHD_ICON_LAST" + suffix),
            value("PM2_SCHD_ICON_ID" + suffix),
        });
    }
    result.monthlyEventCount = value("RUN_MONTH[0]");

    const auto copyArray = [&value](auto& destination, const char* prefix,
                                    std::size_t sourceCount =
                                        std::numeric_limits<std::size_t>::max()) {
        const auto count = std::min(destination.size(), sourceCount);
        for (std::size_t index = 0; index < count; ++index) {
            destination[index] = value(std::string(prefix) + "[" +
                                       std::to_string(index) + "]");
        }
    };
    copyArray(result.workCounters, "RUN_ARBEIT");
    copyArray(result.studyCounters, "RUN_KITAERU");
    copyArray(result.vacationCounters, "RUN_BACANCE");
    copyArray(result.talkCounters, "RUN_TALK");
    copyArray(result.martialCounters, "RUN_MUSYA");
    copyArray(result.townCounters, "RUN_MACHI");
    copyArray(result.healthCounters, "RUN_KENKOH");
    copyArray(result.guardianCounters, "RUN_SYUGOSEI");
    copyArray(result.palaceCounters, "RUN_OSHIRO");
    copyArray(result.harvestCounters, "RUN_SYUKAKUSAI");
    copyArray(result.workGradeCounters, "GRA_ARBEIT");
    copyArray(result.monthlyCounters, "RUN_MONTH");
    copyArray(result.socialCounters, "S_JINMYAKU");
    copyArray(result.eventState, "E_ETC");

    result.numericVariables = runtime_.numericVariables();
    result.stringVariables = runtime_.stringVariables();
    result.fallbackNativeCalls = nativeApi_.fallbackCallCounts();

    result.illnessRate = value("S_BYOUKI");
    result.runawayRate = value("S_HIKOUKA");
    result.socialNetwork = value("S_JINMYAKU[0]");
    result.relationships = {
        value("URA_PRINCE"), value("URA_FATHER"), value("URA_STEWARD"),
    };
    result.illness = value("FLAG_BYOUKI") != 0;
    // The source keeps the current runaway state in FLAG_HIKOUKA.  E_RWAY is
    // a separate event/branch variable consumed by MAINLOOP, so projecting it
    // as the status flag makes a prior runaway event look like a currently
    // runaway daughter (and loses the real status flag entirely).
    result.runaway = value("FLAG_HIKOUKA") != 0;
    result.romance = value("FLAG_RENAI") != 0;
    result.girlBody = value("GIRL_BODY");
    result.girlFace = value("GIRL_FACE");
    result.girlBreast = value("GIRL_BREAST");
    result.girlDameg = value("GIRL_DAMEG");
    result.itemCount = value("ITEM_MAX");

    result.text.currentWindow = value("PM2_TX_CURRENT");
    result.text.bufferSizeMode = std::clamp(
        value("PM2_TX_BUFFER_SIZE_MODE"), 0, 4);
    static constexpr std::array<std::int32_t, 5> textBufferCapacities{
        65500, 32000, 16000, 8000, 4000,
    };
    result.text.bufferCapacity = textBufferCapacities[
        static_cast<std::size_t>(result.text.bufferSizeMode)];
    result.text.glyphSizeMode = std::clamp(
        value("PM2_TX_GLYPH_SIZE"), 0, 3);
    switch (result.text.glyphSizeMode) {
    case 1: result.text.glyphWidth = 32; result.text.glyphHeight = 32; break;
    case 2: result.text.glyphWidth = 16; result.text.glyphHeight = 24; break;
    case 3: result.text.glyphWidth = 16; result.text.glyphHeight = 32; break;
    default: result.text.glyphWidth = 16; result.text.glyphHeight = 16; break;
    }
    result.text.visualCaptureActive = value("PM2_VISUAL_CAPTURE_ACTIVE") != 0;
    result.text.eventCount = value("PM2_TX_EVENT_COUNT");
    result.text.visualText = runtime_.stringVariable("PM2_VISUAL_TEXT");
    result.text.lastText = runtime_.stringVariable("PM2_TX_LAST");
    result.text.lastSourceScript =
        runtime_.stringVariable("PM2_TX_LAST_SOURCE_SCRIPT");
    result.text.lastSourceLine = value("PM2_TX_LAST_SOURCE_LINE");
    for (std::size_t type = 1; type < result.text.wids.size(); ++type) {
        const auto id = static_cast<std::int32_t>(type);
        auto& window = result.text.wids[type];
        window.open = value(textKey("OPEN", id)) != 0;
        window.sourceRasterized =
            sourceOnDisplayPage(textKey("SOURCE_RASTERIZED", id));
        window.x = value(textKey("X", id));
        window.y = value(textKey("Y", id));
        window.width = value(textKey("WIDTH", id));
        window.height = value(textKey("HEIGHT", id));
        window.facePosition = value(textKey("FACE", id));
        window.faceXBytes = value(textKey("FACE_X", id));
        window.faceY = value(textKey("FACE_Y", id));
        window.faceWidthBytes = value(textKey("FACE_WIDTH", id));
        window.faceHeight = value(textKey("FACE_HEIGHT", id));
        window.faceBackup = value(textKey("FACE_BACKUP", id)) != 0;
        window.textXBytes = value(textKey("TEXT_X", id));
        window.textY = value(textKey("TEXT_Y", id));
        window.lineStep = value(textKey("LINE_STEP", id));
        window.columns = value(textKey("COLUMNS", id));
        window.rows = value(textKey("ROWS", id));
        window.glyphColorIndex = std::clamp(
            value(textKey("GLYPH_COLOR", id)), 0, 15);
        window.backgroundColorStyle = std::clamp(
            value(textKey("BACKGROUND_STYLE", id)), 0, 2);
        window.clearActive = value(textKey("CLEAR_ACTIVE", id)) != 0;
        window.clearXBytes = value(textKey("CLEAR_X", id));
        window.clearY = value(textKey("CLEAR_Y", id));
        // KOSO4/WIDTEXT.ASM TEXT_STYLE_01..19 scroll rectangles. WID_TEXT_LOCATE
        // moves SCRL_BASE with the text cursor; these dimensions and the
        // source scroll step remain style-owned.
        if (id == 4) {
            window.scrollWidthBytes = 78;
            window.scrollHeight = 66;
            window.scrollLength = 16;
        } else {
            const bool profile = id >= 16 && id <= 18;
            window.scrollWidthBytes = std::max(
                1, window.width - (id == 12 ? 0 : profile ? 6 : 2));
            window.scrollHeight = std::max(
                1, window.height - (profile ? 22 : 16));
            window.scrollLength = kPc98StandardTextLineStepScanlines;
        }
        window.text = runtime_.stringVariable(textKey("BUFFER", id));
    }

    result.disk.childLoaded = value("PM2_DISK_CHILD_LOADED") != 0;
    result.disk.open = value("PM2_DISK_OPEN") != 0;
    result.disk.sideMenuLines = value("PM2_DISK_SIDE_LINES");
    result.disk.lastOperation = value("PM2_DISK_LAST_OPERATION");
    result.disk.lastSlot = value("PM2_DISK_LAST_SLOT");
    result.disk.lastResult = value("PM2_DISK_LAST_RESULT");
    result.disk.lastSelection = value("PM2_DISK_LAST_SELECTION");
    result.disk.floppySkipped = value("PM2_DISK_FLOPPY_SKIP");
    result.disk.selectedDisk = value("PM2_DISK_SELECTED_DISK");
    result.disk.selectedDrive = value("PM2_DISK_SELECTED_DRIVE");
    for (std::size_t index = 0; index < result.disk.headers.size(); ++index) {
        result.disk.headers[index] =
            runtime_.stringVariable(indexedName("PM2_DISK_HEADER", index));
    }
    for (std::size_t index = 0; index < result.disk.slots.size(); ++index) {
        const auto slot = index + 1U;
        auto& target = result.disk.slots[index];
        target.occupied = value(indexedName("PM2_DISK_SLOT_OCCUPIED", slot)) != 0;
        target.displayed = value(indexedName("PM2_DISK_SLOT_DISPLAYED", slot)) != 0;
        target.year = value(indexedName("PM2_DISK_SLOT_YEAR", slot));
        target.month = value(indexedName("PM2_DISK_SLOT_MONTH", slot));
        target.weekday = value(indexedName("PM2_DISK_SLOT_WEEK", slot));
        target.day = value(indexedName("PM2_DISK_SLOT_DAY", slot));
        target.nameBuffer =
            runtime_.stringVariable(indexedName("PM2_DISK_SLOT_NAME", slot));
        target.message =
            runtime_.stringVariable(indexedName("PM2_DISK_SLOT_MESSAGE", slot));
    }
    result.disk.sideMessage = runtime_.stringVariable("PM2_DISK_SIDE_MESSAGE");
    result.disk.cursorSelection=value("PM2_DISK_CURSOR_SELECTION");
    for(int slot=12;slot<=21;++slot)result.disk.extraSideMessages[slot-12]=runtime_.stringVariable(indexedName("PM2_DISK_SIDE_MESSAGE",slot));
    result.background = video_.displaySurfaceSnapshot();
    result.face = face_;
    result.face.sourceRasterized =
        sourceOnDisplayPage("PM2_TXFACE_RASTERIZED");
    result.girl = girl_;
    result.event = event_;
    result.anime = anime_;
    {
        auto workSurface = animeIndexedAraSurface(video_, anime_.windowType);
        result.anime.workingPixels.assign(640U * 400U, 0U);
        const auto workPixels = workSurface.pixels();
        for (std::uint32_t y = 0; y < workSurface.height(); ++y) {
            std::copy_n(workPixels.begin() + static_cast<std::ptrdiff_t>(
                            static_cast<std::size_t>(y) * workSurface.width()),
                        workSurface.width(),
                        result.anime.workingPixels.begin() +
                            static_cast<std::ptrdiff_t>(
                                static_cast<std::size_t>(y) * 640U));
        }
    }
    result.effect = effect_;
    result.audio = audio_;
    result.item = item_;
    result.tournament = tournament_;
    result.tournamentElementAttributes = tournamentElementAttributes_;
    result.tournamentSourceRasterized =
        sourceOnDisplayPage("PM2_TOUR_SOURCE_RASTERIZED");
    result.palette = palette_;
    result.virtualBackground = virtualBackground_;
    result.virtualBackground.indexedPixels =
        indexedAraSurface(video_, Pc98Ara::Ara001).pixels();

    // MAINLOOP source command identities. Labels are stored as CP932 bytes so
    // they travel through the same PC-98 glyph decoder as retail script text.
    static constexpr std::array<const char*, 9> kMainCommandLabels{
        "\x83\x58\x83\x50\x83\x57\x83\x85\x81\x5b\x83\x8b",
        "\x83\x58\x83\x65\x81\x5b\x83\x5e\x83\x58",
        "\x96\xba\x82\xc6\x98\x62\x82\xb7",
        "\x8c\x92\x8d\x4e\x8a\xc7\x97\x9d",
        "\x83\x76\x83\x8d\x83\x74\x83\x42\x81\x5b\x83\x8b",
        "\x8a\x58\x82\xd6\x8d\x73\x82\xad",
        "\x82\xa8\x8f\xe9\x82\xd6\x8d\x73\x82\xad",
        "\x8e\x9d\x82\xbf\x95\xa8",
        "\x8e\xe7\x8c\xec\x90\xaf"
    };
    result.command.active = value("PM2_MAIN_COMMAND_ACTIVE") != 0;
    result.command.selected = std::clamp(value("PM2_MAIN_COMMAND_SELECTED"), 0, 8);
    for (std::size_t index = 0; index < result.command.entries.size(); ++index) {
        auto& entry = result.command.entries[index];
        entry.commandId = static_cast<int>(index);
        entry.iconId = -1;
        entry.enabled = value(indexedName("PM2_MAIN_COMMAND_ENABLED", index)) != 0;
        // Before the first source PARC(2,101/102), the original command window
        // defaults to enabled. The lazy init marker distinguishes that from an
        // explicit disabled value of zero.
        if (value("PM2_MAIN_COMMAND_INITIALIZED") == 0) entry.enabled = true;
        entry.label = kMainCommandLabels[index];
    }

    result.graph.pageOpen = value("PM2_GR_OPEN") != 0;
    result.graph.lastWindowType = value("PM2_GR_WINDOW_TYPE");
    result.graph.lastWindowHandle = value("PM2_GR_WINDOW_HANDLE");
    result.graph.saveBank = value("PM2_GR_SAVE_BANK");
    result.graph.name.active = value("PM2_GR_NAME_ACTIVE") != 0;
    result.graph.name.sourceRasterized =
        sourceOnDisplayPage("PM2_GR_NAME_SOURCE_RASTERIZED");
    result.graph.name.xBytes = value("PM2_GR_NAME_X");
    result.graph.name.y = value("PM2_GR_NAME_Y");
    result.graph.name.color = value("PM2_GR_NAME_COLOR");
    result.graph.name.size = value("PM2_GR_NAME_SIZE");
    result.graph.name.windowType = value("PM2_GR_NAME_WINDOW_TYPE");
    result.graph.name.handle = value("PM2_GR_NAME_HANDLE");
    result.graph.name.text = runtime_.stringVariable("PM2_GR_NAME");
    const auto nameCount = std::clamp(value("PM2_GR_NAME_COUNT"), 0, 32);
    result.graph.names.reserve(static_cast<std::size_t>(nameCount));
    for (std::int32_t index = 0; index < nameCount; ++index) {
        RetailGraphNameState name;
        name.active = true;
        name.sourceRasterized =
            sourceOnDisplayPage(graphNameKey("SOURCE_RASTERIZED", index));
        name.xBytes = value(graphNameKey("X", index));
        name.y = value(graphNameKey("Y", index));
        name.color = value(graphNameKey("COLOR", index));
        name.size = value(graphNameKey("SIZE", index));
        name.windowType = value(graphNameKey("TYPE", index));
        name.handle = value(graphNameKey("HANDLE", index));
        name.text = runtime_.stringVariable(graphNameKey("TEXT", index));
        result.graph.names.push_back(std::move(name));
    }
    for (std::int32_t handle = 1; handle <= 32; ++handle) {
        auto& window = result.graph.wids[static_cast<std::size_t>(handle)];
        window.active = value(graphKey("ACTIVE", handle)) != 0;
        window.sourceRasterized =
            sourceOnDisplayPage(graphKey("SOURCE_RASTERIZED", handle));
        window.frameSourceRasterized =
            sourceOnDisplayPage(graphKey("FRAME_SOURCE_RASTERIZED", handle));
        window.kind = value(graphKey("KIND", handle));
        window.windowType = value(graphKey("TYPE", handle));
        window.handle = handle;
        window.xBytes = value(graphKey("X", handle));
        window.y = value(graphKey("Y", handle));
        const auto count = std::clamp(value(graphKey("COUNT", handle)), 0, 64);
        if (!window.active || count == 0) continue;
        window.records.reserve(static_cast<std::size_t>(count));
        for (std::int32_t record = 0; record < count; ++record) {
            RetailGraphRecordState row;
            row.label = runtime_.stringVariable(graphKey("LABEL", handle, record));
            row.valueText = runtime_.stringVariable(graphKey("VALUE_TEXT", handle, record));
            row.itemText = runtime_.stringVariable(graphKey("ITEM_TEXT", handle, record));
            row.style = value(graphKey("STYLE", handle, record));
            row.value = value(graphKey("VALUE", handle, record));
            row.iconSourceRasterized =
                sourceOnDisplayPage(graphKey("ICON_SOURCE_RASTERIZED", handle, record));
            row.textSourceRasterized =
                sourceOnDisplayPage(graphKey("TEXT_SOURCE_RASTERIZED", handle, record));
            row.valueSourceRasterized =
                sourceOnDisplayPage(graphKey("VALUE_SOURCE_RASTERIZED", handle, record));
            window.records.push_back(std::move(row));
        }
    }
    return result;
}


void Pc98ScriptSession::loadProgram(const std::vector<std::string>& targets,
                                   bool enforceTextCapacity) {
    // An injected opening PLUS belongs to the program that accepted it.
    pc98KeyInputRequested_ = false;
    if (targets.empty()) {
        active_ = false;
        tickScheduler_.end();
        throw Error("PM-BASIC LOAD boundary contained no script target");
    }
    PmScript merged;
    std::string mergedName;
    std::vector<std::uint8_t> loadedBytes;
    bool textBufferLayoutKnown = true;
    // BBTEXT.ASM BBLD02N passes TEXTPSIZ to DISKLD_FAR and BBUNLOCK;
    // the second decoded file receives TEXTPSIZ - TEXTPLEN. Keep the
    // source-owned capacity for retail packed scripts. The original failure
    // / truncation behavior is not emulated: reject an oversized load before
    // publishing a new program. Unmarked loose host fixtures remain exempt.
    const bool pc98 = enforceTextCapacity &&
        provider_.platform() == ScriptPlatform::Pc98Japanese;
    const auto capacity = static_cast<std::size_t>(
        runtime_.numericVariables().contains("PM2_TX_BUFFER_CAPACITY")
            ? std::clamp(runtime_.variable("PM2_TX_BUFFER_CAPACITY"), 0, 65500)
            : 65500);
    std::size_t sourceAppendOffset = 0;
    bool sourceAppendKnown = true;
    try {
        for (std::size_t index = 0; index < targets.size(); ++index) {
            const auto& target = targets[index];
            const auto document = provider_.load(target);
            const auto marker = std::find(document.bytes.begin(), document.bytes.end(), 0x1aU);
            const bool sourceText = document.wasPacked || marker != document.bytes.end();
            if (pc98 && sourceText) {
                if (document.encodedSize > capacity)
                    throw Error("PC-98 LOAD exceeds TEXTPSIZ encoded capacity: " + target);
                if (sourceAppendKnown) {
                    const auto decodedLength = static_cast<std::size_t>(marker - document.bytes.begin());
                    const auto required = decodedLength + (marker != document.bytes.end() ? 1U : 0U);
                    if (sourceAppendOffset > capacity || required > capacity - sourceAppendOffset)
                        throw Error("PC-98 LOAD exceeds TEXTPSIZ decoded capacity: " + target);
                    // TEXTLENGTH excludes the 1Ah marker; the next file
                    // replaces it rather than appending after it.
                    sourceAppendOffset += decodedLength;
                }
            }
            if (marker == document.bytes.end()) sourceAppendKnown = false;
            const auto physicalBase = loadedBytes.size();
            if (textBufferLayoutKnown) {
                if (index + 1U < targets.size()) {
                    // BBTEXT appends the next file at the first 1Ah marker.
                    const auto end = std::find(document.bytes.begin(),
                                               document.bytes.end(), 0x1aU);
                    if (end == document.bytes.end()) {
                        // Plain host scripts may omit the marker. Keep their
                        // existing execution path without exposing a raw dump
                        // whose physical append point we cannot determine.
                        textBufferLayoutKnown = false;
                        loadedBytes.clear();
                    } else {
                        loadedBytes.insert(loadedBytes.end(), document.bytes.begin(), end);
                    }
                } else {
                    loadedBytes.insert(loadedBytes.end(), document.bytes.begin(),
                                       document.bytes.end());
                    // BBUNLOCK writes a zero WORD after the decoded output.
                    loadedBytes.insert(loadedBytes.end(), 2, 0);
                }
            }
            auto parsed = PmBasicParser::parse(document.logicalName,
                                                     document.bytes,
                                                     provider_.platform());
            if (!mergedName.empty()) {
                mergedName += '+';
            }
            mergedName += document.logicalName;
            if (merged.statements.empty()) {
                merged.name = document.logicalName;
                merged.platform = parsed.platform;
            }
            for (auto& statement : parsed.statements) {
                if (textBufferLayoutKnown && statement.sourceLineOffset)
                    *statement.sourceLineOffset += physicalBase;
                else statement.sourceLineOffset.reset();
            }
            appendScript(merged, parsed);
        }
    } catch (...) {
        // The VM has already left the source program at a LOAD boundary. Do
        // not advertise an active session whose next program failed to load.
        active_ = false;
        tickScheduler_.end();
        throw;
    }
    scriptsLoaded_ += targets.size();
    merged.name = mergedName;
    if (provider_.platform() == ScriptPlatform::Pc98Japanese) {
        runtime_.beginSourceLoad();
        runtime_.setVariable("MY_PUT_BANK", 0);
        selectedPatternBank_ = 0;
        video_.legacyWritePage().selectedBank = 0;
    }
    currentProgram_ = mergedName;
    if (provider_.platform() == ScriptPlatform::Pc98Japanese && textBufferLayoutKnown)
        merged.rawSource = loadedBytes;
    latestScriptTextBufferBytes_ = std::move(loadedBytes);
    loadHistory_.push_back(currentProgram_);
    program_ = std::move(merged);
}

RuntimeResult Pc98ScriptSession::step(std::size_t maxSteps) {
    const auto remember = [this](RuntimeResult result) {
        for (const auto& binding : timer8Mirrors)
            if (runtime_.variable(binding.remaining) != mushaRuntime_.timer8())
                runtime_.setVariable(binding.remaining, mushaRuntime_.timer8());
        // TMVEND belongs to resident shutdown, not a top-level fixture RET.
        if (!active_ && (runtime_.variable("FLAGEXIT") != 0 ||
            result.detail == "END" ||
            result.reason == RuntimeResult::StopReason::UnsupportedStatement ||
            result.reason == RuntimeResult::StopReason::NotCompiledLine))
            tickScheduler_.end();
        lastResult_ = result;
        return result;
    };
    if (!active_) {
        RuntimeResult result;
        result.reason = RuntimeResult::StopReason::EndOfScript;
        result.detail = "script session is inactive";
        return remember(std::move(result));
    }
    RuntimeResult aggregate;
    aggregate.reason = RuntimeResult::StopReason::EndOfScript;
    if (maxSteps == 0) {
        aggregate.reason = RuntimeResult::StopReason::StepLimit;
        aggregate.detail = "script session step budget is zero";
        return remember(std::move(aggregate));
    }
    std::size_t remainingSteps = maxSteps;
    const auto invokeBbloopUserWait = [this, &aggregate](
        const PmSourceLocation& location) {
        PmBasicAbiState abi;
        abi.callOrigin = PmBasicAbiCallOrigin::HostGenerated;
        abi.sourceScript = location.script;
        abi.sourceLine = location.line;
        abi.sourceColumn = location.column;
        abi.readVariable = [this](const std::string& name) {
            return runtime_.variable(name);
        };
        abi.writeVariable = [this](std::string name, std::int32_t value) {
            runtime_.setVariable(std::move(name), value);
        };
        if (!nativeApi_.invoke("WAITU", abi)) {
            throw Error("retail BBLOOP requires the WAITU native service");
        }
        ++aggregate.nativeCallCount;
        ++totalNativeCalls_;
        if (!abi.yield) return false;

        NativeCallTrace trace;
        trace.location = location;
        trace.name = "WAITU";
        trace.abi = std::move(abi);
        aggregate.reason = RuntimeResult::StopReason::FirstNativeCall;
        aggregate.nativeCall = std::move(trace);
        aggregate.stoppedAt = location;
        aggregate.detail = aggregate.nativeCall->abi.yieldReason;
        return true;
    };
    // A single retail month normally crosses dozens of LOAD boundaries.  The
    // budget is global to this call, rather than being reset for each loaded
    // script, so trace results represent an actual execution window.
    for (std::size_t transition = 0; transition < 8192 && remainingSteps > 0;
         ++transition) {
        if (pendingBbloopMainLoopRestart_) {
            // BBLOOP checks FLAGEXIT before branching on BBCOMPLIN's AX.
            if (provider_.platform() == ScriptPlatform::Pc98Japanese &&
                runtime_.variable("FLAGEXIT") != 0) {
                pendingBbloopMainLoopRestart_.reset();
                aggregate.reason = RuntimeResult::StopReason::EndOfScript;
                aggregate.detail = "BBLOOP resident FLAGEXIT";
                active_ = false;
                return remember(std::move(aggregate));
            }
            const auto location = *pendingBbloopMainLoopRestart_;
            if (invokeBbloopUserWait(location)) {
                return remember(std::move(aggregate));
            }
            pendingBbloopMainLoopRestart_.reset();
            aggregate.loadTargets = {"MAINLOOP"};
            loadProgram(aggregate.loadTargets);
            continue;
        }
        const auto result = runtime_.resume(program_, remainingSteps);
        aggregate.steps += result.steps;
        aggregate.nativeCallCount += result.nativeCallCount;
        aggregate.recoveredErrorCount += result.recoveredErrorCount;
        if (result.recoveredErrorAt) {
            aggregate.recoveredErrorAt = result.recoveredErrorAt;
            aggregate.recoveredError = result.recoveredError;
        }
        totalSteps_ += result.steps;
        totalNativeCalls_ += result.nativeCallCount;
        aggregate.nativeCall = result.nativeCall;
        aggregate.stoppedAt = result.stoppedAt;
        aggregate.detail = result.detail;
        aggregate.reason = result.reason;
        // BBLOOP observes the resident FLAGEXIT after BBCOMPLIN, even if
        // that line yielded to host input or requested a new source script.
        // An exit must win over a pending LOAD or native wait boundary.
        if (provider_.platform() == ScriptPlatform::Pc98Japanese &&
            runtime_.variable("FLAGEXIT") != 0 &&
            result.reason != RuntimeResult::StopReason::UnsupportedStatement) {
            aggregate.reason = RuntimeResult::StopReason::EndOfScript;
            aggregate.detail = "BBLOOP resident FLAGEXIT";
            active_ = false;
            return remember(std::move(aggregate));
        }
        if (result.reason == RuntimeResult::StopReason::NotCompiledLine &&
            provider_.platform() == ScriptPlatform::Pc98Japanese) {
            pendingBbloopMainLoopRestart_ = result.stoppedAt.value_or(
                PmSourceLocation{currentProgram_, 0, 0});
            remainingSteps -= std::min(result.steps, remainingSteps);
            continue;
        }
        if (result.reason != RuntimeResult::StopReason::ScriptLoad) {
            if (result.reason == RuntimeResult::StopReason::EndOfScript ||
                result.reason == RuntimeResult::StopReason::UnsupportedStatement ||
                result.reason == RuntimeResult::StopReason::NotCompiledLine) {
                active_ = false;
            }
            return remember(std::move(aggregate));
        }
        // LOAD already executed: install its target even at the slice boundary.
        // Otherwise the next step resumes after LOAD in the old script.
        remainingSteps -= std::min(result.steps, remainingSteps);
        aggregate.loadTargets = result.loadTargets;
        if (result.loadTargets.empty()) {
            active_ = false;
            return remember(std::move(aggregate));
        }
        // TEST.TXT jumps straight to SSRUNS, bypassing MAINLOOP's
        // SCHEDULE_SYU. In the host --debug convenience mode prepare the
        // same four resident schedule WORDs as the normal festival entry.
        // SSALEND sets SCH_NOW=1, so an unprepared schedule (count=0)
        // otherwise runs unrelated training after the contest. Do not
        // change retail scripts or the original keyboard-unlocked debug path.
        if (developerShopsEnabled_ && currentProgram_ == "TEST.TXT" &&
            result.loadTargets.size() == 1 &&
            normalized(result.loadTargets.front()) == "SSRUNS.TXT") {
            runtime_.setVariable("SCHED_SECTION[0]", 4);
            runtime_.setVariable("SCHED_WORKS[0]", 0);
            runtime_.setVariable("SCH_COUNT", 1);
            runtime_.setVariable("SCH_NOW", 0);
        }
        loadProgram(result.loadTargets);
    }
    aggregate.reason = RuntimeResult::StopReason::StepLimit;
    aggregate.detail = remainingSteps == 0
                           ? "step budget exhausted"
                           : "script LOAD transition limit reached";
    return remember(std::move(aggregate));
}

} // namespace pm2
