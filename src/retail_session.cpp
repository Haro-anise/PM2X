#include "pm2/retail_session.hpp"
#include "pm2/pc98_layout.hpp"
#include "pm2/pc98_video_wid.hpp"
#include "pm2/startup_selector.hpp"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <vector>
#include <stdexcept>
#include <system_error>
#include <string_view>

namespace pm2 {
namespace {

std::uint64_t defaultHostTick60() noexcept {
    const auto elapsed = std::chrono::steady_clock::now().time_since_epoch();
    const auto ns = std::chrono::duration_cast<std::chrono::nanoseconds>(elapsed).count();
    if (ns <= 0) return 0;
    const auto whole = static_cast<std::uint64_t>(ns / 1'000'000'000LL);
    const auto fraction = static_cast<std::uint64_t>(ns % 1'000'000'000LL);
    return whole * std::uint64_t{60} +
           fraction * std::uint64_t{60} / std::uint64_t{1'000'000'000};
}

std::string_view nativeForWait(PendingHostWaitKind kind,
                               std::string_view pendingNative) noexcept {
    switch (kind) {
    case PendingHostWaitKind::Timer1:
        if (pendingNative == "PARC" || pendingNative == "PIC" ||
            pendingNative == "WWGIRL" || pendingNative == "WWTOUR" ||
            pendingNative == "EFC" || pendingNative == "TXPAUSE" ||
            pendingNative == "ITEMSLCT" || pendingNative == "ITEMST" || pendingNative == "SLCT" ||
            pendingNative == "SLCTX" || pendingNative == "WWMUSYA" || pendingNative == "TXT" ||
            pendingNative == "TXA" || pendingNative == "TXJP" || pendingNative == "TXPOINT" ||
            pendingNative == "TXGOLD" || pendingNative == "TXS2KETA" ||
            pendingNative == "PTX" || pendingNative == "PTF")
            return pendingNative;
        if (pendingNative == "__PM2_TEXT_TIMER") return pendingNative;
        return "WAIT1";
    case PendingHostWaitKind::Timer2: return "WAIT2";
    case PendingHostWaitKind::Timer7:
        return pendingNative == "MUSIC" || pendingNative == "WWANIME"
            ? pendingNative : std::string_view{};
    case PendingHostWaitKind::UserAck:
        if (pendingNative == "PARC") return "PARC";
        if (pendingNative == "TXPAUSE" || pendingNative == "PTLD" ||
            pendingNative == "PTLA") return pendingNative;
        return "WAITU";
    case PendingHostWaitKind::MouseButton:
        return pendingNative == "TXF" ? pendingNative : "MUSWAT";
    case PendingHostWaitKind::None: break;
    }
    return {};
}

} // namespace

RetailSession::RetailSession(std::filesystem::path pc98Root)
    : pc98Root_(pc98Root), provider_(ScriptProvider::open(pc98Root)), visualCatalog_(),
      session_(provider_) {
    visualCatalog_.loadItemIcons(provider_.resources());
    visualCatalog_.loadHudPatterns(provider_.resources());
    visualCatalog_.loadNewGameFrames(provider_.resources());
    visualCatalog_.loadMainCommandPattern(provider_.resources());
    visualCatalog_.loadSpecialTextFramePatterns(provider_.resources());
    visualCatalog_.loadFrameCornerPatterns(provider_.resources());
    session_.setPc98VisualCatalog(&visualCatalog_);
    session_.setInteractive(true);
    refreshView();
}

void RetailSession::refreshView() {
    view_ = make_game_state_view(session_);
    const bool sourceSelectorActive =
        view_.pendingInput == PendingInputKind::Dialog &&
        view_.sourceSelectorOrigin &&
        (view_.pendingNative == "SLCT" || view_.pendingNative == "SLCTX" ||
         view_.pendingNative == "WWMUSYA") &&
        session_.runtime().variable("PM2_SLCT_FRAME_ACTIVE") != 0;
    sourceDialogFocusedOption_ = sourceSelectorActive && view_.sourceSelectorFocusLive
        ? session_.runtime().variable("PM2_SLCT_FOCUS") : -1;
    if (!sourceSelectorActive) sourceSelectorDragging_ = false;
    const auto sourceLoadSerial = session_.hostLoadSerial();
    if (sourceLoadSerial != observedSourceLoadSerial_) {
        observedSourceLoadSerial_ = sourceLoadSerial;
        sourceSelectorDragging_ = false;
        session_.clearPendingMushaInput();
        hostWait_.clear();
        screenContext_.hardBoundary(HostScreenOwner::Retail);
        battleCallObserved_ = false;
        battleReturnPending_ = false;
        battleScriptsLoadedAtEntry_ = session_.scriptsLoaded();
        observedMushaPresentationSerial_ = session_.mushaPresentationSerial();
        suppressSaveLoadModalUntilClosed_ = true;
    } else {
        synchronizeBattleOwner();
    }

    if (!view_.disk.open) {
        suppressSaveLoadModalUntilClosed_ = false;
    }
    if (view_.disk.open && !suppressSaveLoadModalUntilClosed_) {
        screenContext_.openModal(HostScreenModal::SaveLoad);
    } else if (screenContext_.modal == HostScreenModal::SaveLoad) {
        screenContext_.closeModal();
    }
}

void RetailSession::synchronizeBattleOwner() {
    const auto serial = session_.mushaPresentationSerial();
    const bool fieldHandoff = serial != observedMushaPresentationSerial_;
    observedMushaPresentationSerial_ = serial;
    const bool fieldCleared = fieldHandoff && session_.mushaPresentationCleared();
    if (session_.inBattleMode()) {
        if (!battleCallObserved_) {
            battleScriptsLoadedAtEntry_ = session_.scriptsLoaded();
        }
        battleCallObserved_ = true;
        battleReturnPending_ = false;
        if (screenContext_.baseOwner == HostScreenOwner::Retail &&
            view_.musha.active && !session_.mushaPresentationCleared())
            (void)screenContext_.enterMushaField();
        if (screenContext_.baseOwner != HostScreenOwner::Battle)
            (void)screenContext_.enterBattle();
        return;
    }
    if (battleCallObserved_) {
        battleCallObserved_ = false;
        battleReturnPending_ = screenContext_.baseOwner == HostScreenOwner::Battle;
    }
    // Source BATLE_MODE may return before its aftermath is drawn. Observe
    // the actual WWMUSYA redraw/mode clear, not the script's battle result.
    // Non-field combat (tournament) keeps its presentation until LOAD.
    if (battleReturnPending_) {
        const bool fieldBattle = screenContext_.battleReturnOwner == HostScreenOwner::MushaField;
        if (fieldCleared || view_.pendingInput == PendingInputKind::MainMenu ||
            !session_.active()) {
            (void)screenContext_.returnFromBattleToRetail();
            battleReturnPending_ = false;
        } else if ((fieldBattle && (fieldHandoff ||
                    view_.pendingInput == PendingInputKind::MushaField)) ||
                   (!fieldBattle && session_.scriptsLoaded() != battleScriptsLoadedAtEntry_)) {
            (void)screenContext_.returnFromBattle();
            battleReturnPending_ = false;
        }
    }
    if (!battleReturnPending_ && fieldCleared &&
        screenContext_.baseOwner == HostScreenOwner::MushaField) {
        (void)screenContext_.returnToRetail();
    } else if (!battleReturnPending_ && view_.musha.active &&
        view_.pendingInput == PendingInputKind::MushaField &&
        screenContext_.baseOwner == HostScreenOwner::Retail) {
        (void)screenContext_.enterMushaField();
    } else if (!battleReturnPending_ && !view_.musha.active &&
               screenContext_.baseOwner == HostScreenOwner::MushaField) {
        (void)screenContext_.returnToRetail();
    }
}

bool RetailSession::consumePlatformStartupYield() {
    const auto& last = session_.lastResult();
    if (last.reason != RuntimeResult::StopReason::FirstNativeCall ||
        !last.nativeCall || !last.nativeCall->abi.yield) {
        return false;
    }

    // Hardware choices belong to the player, including convenience entry.
    // The optional MIDI board changes the number and order of prompts.
    // Never guess a default or consume a selector based on text/line number.
    // Replay an explicit New/Load request exactly once into the source's
    // initial title selector. Cancellation thereafter belongs to PM-BASIC.
    if (startupChoice_ && sourceTitleSelectorPending(view_)) {
        session_.setDialogSelection(*startupChoice_);
        startupChoice_.reset();
        return true;
    }
    return false;
}

bool RetailSession::startNewGame() {
    return startNewGameAt(defaultHostTick60());
}

bool RetailSession::startNewGameAt(std::uint64_t hostTick) {
    return startInteractiveNewGameAt(hostTick);
}

bool RetailSession::startInteractiveNewGameAt(std::uint64_t hostTick) {
    startupChoice_ = 0;
    session_.setInteractive(true);
    session_.start("START.TXT");
    commitHardBoundary(HostScreenOwner::Retail, hostTick);
    return advanceAt(hostTick);
}

bool RetailSession::startFromTitleAt(std::uint64_t hostTick) {
    startupChoice_.reset();
    session_.setInteractive(true);
    session_.start("START.TXT");
    // The production title path reaches NAMEIN.COM through PARAINIT's New
    // option. The source owns its startup prompts.
    commitHardBoundary(HostScreenOwner::Retail, hostTick);
    return advanceAt(hostTick);
}

bool RetailSession::startLoadGame() {
    return startLoadGameAt(defaultHostTick60());
}

bool RetailSession::startLoadGameAt(std::uint64_t hostTick) {
    startupChoice_ = 1;
    session_.setInteractive(true);
    session_.start("START.TXT");
    commitHardBoundary(HostScreenOwner::Retail, hostTick);
    return advanceAt(hostTick);
}

bool RetailSession::advance(std::size_t maxSteps) {
    return advanceAt(defaultHostTick60(), maxSteps);
}

bool RetailSession::advanceAt(std::uint64_t hostTick, std::size_t maxSteps) {
    session_.setHostTick60(hostTick);
    // IRQs may expire the source timer, but must not overwrite the unpresented
    // opening raster. F3 only clears source timers, never this host barrier.
    if (openingFrameAwaitingPresentation()) return true;
    updateSourceTextWaitCursorAt(hostTick);
    if (hostWait_.active()) {
        (void)interruptClearedSourceTimer();
        const auto& lastResult = session_.lastResult();
        if (hostWait_.kind == PendingHostWaitKind::Timer1 &&
            view_.pendingNative == "PARC" &&
            lastResult.detail == "PC-98 timer/key poll") {
            const auto keyTen = session_.readKeyTen();
            if (keyTen.special == 3 || keyTen.special == 4)
                (void)hostWait_.interrupt(screenContext_.generation);
        }
        if (!hostWaitReadyAt(hostTick)) {
            refreshView();
            return true;
        }
        const auto nativeName = nativeForWait(hostWait_.kind, view_.pendingNative);
        if (nativeName.empty() || !session_.resumeHostWait(nativeName)) {
            refreshView();
            return false;
        }
        hostWait_.clear();
    }

    if (!session_.active()) {
        refreshView();
        return false;
    }
    for (int guard = 0; guard < 32 && session_.active(); ++guard) {
        const auto result = session_.step(maxSteps);
        refreshView();
        if (result.reason == RuntimeResult::StopReason::FirstNativeCall) {
            if (consumePlatformStartupYield()) {
                continue;
            }
            if (view_.pendingHostWait != PendingHostWaitKind::None) {
                hostWait_ = HostWaitState{view_.pendingHostWait,
                                          screenContext_.generation,
                                          hostTick,
                                          view_.pendingWaitTicks,
                                          false};
                updateSourceTextWaitCursorAt(hostTick);
                if (openingPresentationSync_ &&
                    (view_.currentProgram == "OPENING.TXT" ||
                     view_.pendingSourceScript == "OPENING.TXT")) {
                    openingFrameGeneration_ = screenContext_.generation;
                    return true; // even an already-expired source timer needs a present
                }
                // Timer waits with no remaining ticks are not expected to
                // yield, but tolerate such a source edge without adding an
                // artificial frame stall.
                if (view_.pendingHostWait != PendingHostWaitKind::UserAck &&
                    view_.pendingWaitTicks == 0) {
                    const auto nativeName = nativeForWait(hostWait_.kind,
                                                          view_.pendingNative);
                    if (!nativeName.empty() && session_.resumeHostWait(nativeName)) {
                        hostWait_.clear();
                        continue;
                    }
                }
                return true;
            }
            return true;
        }
        if (result.reason == RuntimeResult::StopReason::UnsupportedStatement ||
            result.reason == RuntimeResult::StopReason::NotCompiledLine ||
            result.reason == RuntimeResult::StopReason::EndOfScript) {
            return false;
        }
        if (result.reason == RuntimeResult::StopReason::StepLimit) {
            return true;
        }
    }
    refreshView();
    return session_.active();
}

RetailProgressState RetailSession::progress() const {
    RetailProgressState state;
    state.sourceScript = view_.pendingSourceScript.empty()
                             ? view_.currentProgram
                             : view_.pendingSourceScript;
    state.nativeName = view_.pendingNative;
    state.detail = session_.lastResult().detail;
    if (session_.lastResult().nativeCall) {
        state.nativeName = session_.lastResult().nativeCall->name;
        state.sourceLocation = session_.lastResult().nativeCall->location;
    } else if (session_.lastResult().stoppedAt) {
        state.sourceLocation = session_.lastResult().stoppedAt;
    }
    if (state.sourceLocation && !state.sourceLocation->script.empty())
        state.sourceScript = state.sourceLocation->script;

    const auto reason = session_.lastResult().reason;
    if (reason == RuntimeResult::StopReason::UnsupportedStatement ||
        reason == RuntimeResult::StopReason::NotCompiledLine) {
        state.kind = RetailProgressKind::Fault;
        return state;
    }
    if (!session_.active()) {
        state.kind = RetailProgressKind::Finished;
        return state;
    }
    if (reason == RuntimeResult::StopReason::StepLimit) {
        state.kind = RetailProgressKind::BudgetContinuation;
        return state;
    }
    const auto pendingWait = hostWait_.active()
                                 ? hostWait_.kind
                                 : view_.pendingHostWait;
    if (pendingWait != PendingHostWaitKind::None) {
        state.kind = pendingWait == PendingHostWaitKind::UserAck
                         ? RetailProgressKind::UserAcknowledgement
                         : pendingWait == PendingHostWaitKind::MouseButton
                               ? RetailProgressKind::MouseButtonWait
                               : RetailProgressKind::TimedWait;
        return state;
    }
    if ((state.nativeName == "KEYANY" || state.nativeName == "KEYOFW") &&
        session_.lastResult().nativeCall &&
        session_.lastResult().nativeCall->abi.yield &&
        session_.lastResult().nativeCall->abi.repeatOnYield) {
        state.kind = RetailProgressKind::KeyboardWait;
        return state;
    }
    if (state.detail == "WIDDIRSL release wait" ||
        (state.nativeName == "WWMUSYA" &&
        (state.detail == "WWMUSYA field effect" ||
         state.detail == "WWMUSYA map shift" ||
         state.detail == "WWMUSYA camp redraw" ||
         state.detail == "WWMUSYA map selection closing"))) {
        state.kind = RetailProgressKind::MushaFieldEffect;
        return state;
    }
    if (view_.pendingInput == PendingInputKind::MushaField) {
        state.kind = RetailProgressKind::MushaFieldInput;
        return state;
    }
    if (view_.pendingInput != PendingInputKind::None) {
        state.kind = RetailProgressKind::Choice;
        return state;
    }
    if (reason == RuntimeResult::StopReason::FirstNativeCall) {
        state.kind = RetailProgressKind::UnclassifiedYield;
        return state;
    }
    state.kind = RetailProgressKind::BudgetContinuation;
    return state;
}

bool RetailSession::pumpFrameAt(std::uint64_t hostTick,
                                std::size_t maxSteps) {
    if (!screenContext_.ownsRetailRuntime()) return false;

    if (openingFrameAwaitingPresentation()) {
        session_.setHostTick60(hostTick);
        return false;
    }
    const auto state = progress();
    if (state.kind == RetailProgressKind::Finished ||
        state.kind == RetailProgressKind::Fault ||
        state.kind == RetailProgressKind::UnclassifiedYield) {
        return false;
    }

    if (lastFramePumpGeneration_ == screenContext_.generation &&
        lastFramePumpTick_ && hostTick <= *lastFramePumpTick_) {
        return false;
    }

    // VRMSCROLL is a foreground loop: TMVSET -> MOV1VR -> TMVEWT.
    // If presentation is slower than the source clock, resume each elapsed
    // IRQ boundary instead of discarding all but the final one. Never
    // fabricate IRQs, skip a MOV1VR, or replay user-input boundaries.
    const auto sourceTick = session_.lastHostTick60();
    if (!openingPresentationSync_ &&
        view_.pendingReason == "OPENING.COM frame pacing" && sourceTick &&
        hostTick > *sourceTick && hostTick - *sourceTick > 1) {
        bool updated = false;
        for (auto tick = *sourceTick + 1; tick < hostTick &&
             view_.pendingReason == "OPENING.COM frame pacing"; ++tick) {
            updated = pumpFrameAt(tick, maxSteps) || updated;
        }
        return pumpFrameAt(hostTick, maxSteps) || updated;
    }
    lastFramePumpGeneration_ = screenContext_.generation;
    lastFramePumpTick_ = hostTick;

    // The source timer interrupt continues while retail code waits for a
    // timer, key, mouse button, or user acknowledgement. Advance host-backed
    // source ticks without retrying the suspended BASIC instruction.
    session_.setHostTick60(hostTick);
    // INTPLT -> PLTOLT -> C1PLSET writes the live DAC while BASIC waits.
    // Publish those writes even when no VM instruction can resume this frame.
    // Keep the VRAM/selector snapshot and the original wait deadline intact.
    const auto& palette = session_.livePalette();
    if (view_.palette.committedDisplay.revision != palette.committedDisplay.revision ||
        view_.palette.committedDisplay.active != palette.committedDisplay.active) {
        view_.palette = palette;
    }
    updateSourceTextWaitCursorAt(hostTick);
    if (state.kind == RetailProgressKind::UserAcknowledgement &&
        view_.pendingNative == "WAITU" && pollSourceUserWaitMouse()) {
        (void)advanceAt(hostTick, maxSteps);
        return true;
    }
    if (state.kind == RetailProgressKind::UserAcknowledgement &&
        (view_.pendingNative == "TXPAUSE" ||
         ((view_.pendingNative == "PTLD" || view_.pendingNative == "PTLA") &&
          session_.lastResult().detail == "WIDDISK MSWWAT button wait"))) {
        const auto buttons = session_.readDelayedMouseButtons();
        if ((buttons.leftDown || buttons.rightDown) &&
            acknowledgeUserWait(screenContext_.generation)) {
            (void)advanceAt(hostTick, maxSteps);
            return true;
        }
    }

    switch (state.kind) {
    case RetailProgressKind::KeyboardWait:
        return false;
    case RetailProgressKind::TimedWait:
    case RetailProgressKind::MouseButtonWait:
    case RetailProgressKind::MushaFieldInput:
    case RetailProgressKind::MushaFieldEffect:
    case RetailProgressKind::BudgetContinuation:
        break;
    case RetailProgressKind::Choice:
        // RPGREAD's -2 keeps the child active; resume on the source timer,
        // not just when the user supplies a choice. Ordinary dialogs stay idle.
        if (view_.pendingNative == "WWMUSYA" &&
            session_.runtime().variable("PM2_MUSHA_SELECT_PHASE") == 1 &&
            session_.runtime().variable("PM2_MUSHA_SELECT_WAIT") == 0)
            break;
        return false;
    case RetailProgressKind::UserAcknowledgement:
        return false;
    case RetailProgressKind::Finished:
    case RetailProgressKind::Fault:
    case RetailProgressKind::UnclassifiedYield:
        return false;
    }

    (void)interruptClearedSourceTimer();
    if ((state.kind == RetailProgressKind::TimedWait ||
         state.kind == RetailProgressKind::MouseButtonWait) &&
        !hostWaitReadyAt(hostTick)) {
        return false;
    }
    (void)advanceAt(hostTick, maxSteps);
    return true;
}

bool RetailSession::pollSourceUserWaitMouse() {
    if (hostWait_.kind != PendingHostWaitKind::UserAck ||
        hostWait_.generation != screenContext_.generation ||
        view_.pendingNative != "WAITU") return false;
    constexpr auto released = "PM2_USER_WAIT_MOUSE_RELEASED";
    const auto& raw = session_.hostMouseState();
    if (session_.runtime().variable(released) == 0) {
        // MUSWAT: the event-thread snapshot is stable for five synchronous
        // released polls. Never substitute five elapsed display frames.
        if (raw.leftDown() || raw.rightDown()) return false;
        session_.setHostNumericVariable(released, 1);
    }
    // USERWAIT calls MSCMOV, which uses MUSWRD (shared button-delay state).
    const auto buttons = session_.readDelayedMouseButtons();
    return (buttons.leftDown || buttons.rightDown) &&
           acknowledgeUserWait(screenContext_.generation);
}

bool RetailSession::acknowledgeUserWait(std::uint64_t generation) {
    if (generation == screenContext_.generation &&
        hostWait_.kind == PendingHostWaitKind::UserAck &&
        (view_.pendingNative == "PTLD" || view_.pendingNative == "PTLA") &&
        session_.lastResult().detail == "WIDDISK MSWWAT button wait") {
        session_.setHostNumericVariable("PM2_MSWWAT_DISK_ERROR_RESUME", 1);
        session_.setHostNumericVariable("PM2_MSWWAT_ACTIVE", 0);
        session_.setHostNumericVariable("PM2_MSWWAT_TICK_IN_CYCLE", 0);
    }
    if (generation == screenContext_.generation &&
        hostWait_.kind == PendingHostWaitKind::UserAck &&
        view_.pendingNative == "TXPAUSE") {
        session_.setHostNumericVariable("PM2_MSWWAT_ACTIVE", 0);
        session_.setHostNumericVariable("PM2_MSWWAT_TICK_IN_CYCLE", 0);
    }
    if (generation == screenContext_.generation &&
        hostWait_.kind == PendingHostWaitKind::UserAck &&
        view_.pendingNative == "WAITU") {
        session_.setHostNumericVariable("PM2_USER_WAIT_HOST_ACK", 1);
    }
    return hostWait_.acknowledge(generation);
}

bool RetailSession::requestOpeningSkip() noexcept {
    if (!screenContext_.ownsRetail()) return false;
    if (view_.currentProgram != "OPENING.TXT" &&
        view_.pendingSourceScript != "OPENING.TXT") {
        return false;
    }
    session_.requestScriptSkip();
    openingFrameGeneration_.reset();
    if (view_.pendingNative == "PARC" && hostWait_.active()) {
        (void)hostWait_.interrupt(screenContext_.generation);
    }
    return true;
}

bool RetailSession::interruptClearedSourceTimer() {
    if ((hostWait_.kind != PendingHostWaitKind::Timer1 &&
         hostWait_.kind != PendingHostWaitKind::Timer2 &&
         hostWait_.kind != PendingHostWaitKind::Timer7) || hostWait_.acknowledged ||
        view_.pendingHostWait != hostWait_.kind)
        return false;
    // A deadline cached on yield must not outlive its actual source word,
    // including when F3 is released between the IRQ and the host pump.
    return sourceHostTimerRemaining(session_, view_) == 0 &&
           hostWait_.interrupt(screenContext_.generation);
}

bool RetailSession::hostWaitReadyAt(std::uint64_t hostTick) const noexcept {
    if (!hostWait_.active() || hostWait_.generation != screenContext_.generation)
        return false;
    if (hostWait_.kind == PendingHostWaitKind::Timer1 ||
        hostWait_.kind == PendingHostWaitKind::Timer2 ||
        hostWait_.kind == PendingHostWaitKind::Timer7) {
        // Source WORD, not a stale host deadline, controls completion after
        // TMVSTP/CNT, TMVLOD or F3. Explicit key interrupts still work.
        return hostWait_.acknowledged || sourceHostTimerRemaining(session_, view_) == 0;
    }
    return hostWait_.ready(hostTick, screenContext_.generation);
}

bool RetailSession::setHostKeyPressedAt(Pc98HostKey key, bool pressed,
                                        std::uint64_t hostTick) {
    // Finish elapsed scroll IRQ boundaries under the old matrix before a
    // change to F3; applying the new key retroactively would change pacing.
    if (key == Pc98HostKey::F3 &&
        view_.pendingReason == "OPENING.COM frame pacing")
        (void)pumpFrameAt(hostTick);
    const auto previousMouse = session_.hostMouseState();
    const auto previousKeys = session_.sourceKeyTable();
    // Sample elapsed IRQs with the preceding key matrix. New key state
    // affects only subsequent source interrupts.
    session_.setHostTick60(hostTick);
    session_.setHostKeyPressed(key, pressed);
    const auto currentKeys = session_.sourceKeyTable();
    if (key == Pc98HostKey::F3) return true;
    // Do not additionally route the completed developer chord's ESC to
    // the host shell as a Back action. Raw source mouse state is retained.
    if (currentKeys[8] == 0x02 && currentKeys[15] == 0x04 &&
        currentKeys[5] == 0x02 && currentKeys[0] == 0x01 && currentKeys[1] == 0x10)
        return true;
    const bool stopKeyRising = key == Pc98HostKey::Stop && pressed &&
        (previousKeys[0] & 0x40U) == 0U &&
        session_.hostStopKeyPressed();
    if (stopKeyRising && session_.stopKeyEnabled()) {
        // V98KEYBO redirects the interrupted PC-98 stack to XSTOPX when
        // STOPKEY_FLAG is armed. The host equivalent lets the app perform its
        // normal process shutdown after this input boundary.
        stopRequested_ = true;
        hostWait_.clear();
        return true;
    }
    if (screenContext_.owner() == HostScreenOwner::MushaField &&
        view_.pendingInput == PendingInputKind::MushaField) {
        // These matrix keys are sampled by WIDDIRSL, not the shell's
        // single-direction/confirm/page semantic actions.
        switch (key) {
        case Pc98HostKey::ArrowLeft: case Pc98HostKey::ArrowRight:
        case Pc98HostKey::ArrowUp: case Pc98HostKey::ArrowDown:
        case Pc98HostKey::Numpad2: case Pc98HostKey::Numpad4:
        case Pc98HostKey::Numpad6: case Pc98HostKey::Numpad8:
        case Pc98HostKey::Z: case Pc98HostKey::X: case Pc98HostKey::Space:
        case Pc98HostKey::Enter: case Pc98HostKey::PageUp:
        case Pc98HostKey::Insert: case Pc98HostKey::Escape:
        case Pc98HostKey::Tab: case Pc98HostKey::PageDown: case Pc98HostKey::Delete:
            if (pressed && previousKeys != currentKeys) (void)advanceAt(hostTick);
            return true;
        default: break;
        }
    }
    const bool plusRising = pressed && previousKeys != currentKeys &&
        (key == Pc98HostKey::MainPlus || key == Pc98HostKey::NumpadPlus);
    if (plusRising && screenContext_.ownsRetail() &&
        view_.pendingInput == PendingInputKind::NewGameSetup &&
        view_.newGameSetup.stage == NewGameSetupStage::FamilyName &&
        session_.submitNewGameSetupSkip()) {
        (void)advanceAt(hostTick);
        return true;
    }
    // KEYMUS virtual buttons are part of the same source mouse state as
    // physical buttons. Track release/press edges for WAITU here too.
    if (hostWait_.kind == PendingHostWaitKind::UserAck &&
        view_.pendingNative == "WAITU") {
        const auto& currentMouse = session_.hostMouseState();
        if (previousMouse.leftDown() != currentMouse.leftDown() ||
            previousMouse.rightDown() != currentMouse.rightDown()) {
            session_.setHostTick60(hostTick);
            if (pollSourceUserWaitMouse()) (void)advanceAt(hostTick);
            return true;
        }
    }
    if (hostWait_.kind == PendingHostWaitKind::MouseButton &&
        (view_.pendingNative == "MUSWAT" || view_.pendingNative == "TXF")) {
        const auto& currentMouse = session_.hostMouseState();
        const bool effectiveButtonsChanged =
            previousMouse.leftDown() != currentMouse.leftDown() ||
            previousMouse.rightDown() != currentMouse.rightDown();
        if (effectiveButtonsChanged &&
            hostWait_.interrupt(screenContext_.generation)) {
            (void)advanceAt(hostTick);
            return true;
        }
    }
    if (previousKeys != session_.sourceKeyTable() &&
        session_.lastResult().nativeCall &&
        (session_.lastResult().nativeCall->name == "KEYANY" ||
         session_.lastResult().nativeCall->name == "KEYOFW") &&
        session_.resumeHostWait(session_.lastResult().nativeCall->name)) {
        (void)advanceAt(hostTick);
        return true;
    }
    if (!pressed || view_.pendingNative != "PARC") return false;

    if (hostWait_.kind == PendingHostWaitKind::Timer1 &&
        session_.lastResult().detail == "PC-98 timer/key poll") {
        const auto keyTen = session_.readKeyTen();
        if (keyTen.special == 3 || keyTen.special == 4) {
            // Explicit source PLUS/ESC can interrupt a display wait; preserve
            // even a press/release occurring in the same SDL event batch.
            openingFrameGeneration_.reset();
            (void)advanceAt(hostTick);
            return true;
        }
    }

    if (hostWait_.kind != PendingHostWaitKind::UserAck ||
        session_.lastResult().detail !=
            "PC-98 mouse-button wait (PARC 10)") {
        return false;
    }
    const auto& currentMouse = session_.hostMouseState();
    const bool virtualButtonPressed =
        (!previousMouse.keyboardLeftDown && currentMouse.keyboardLeftDown) ||
        (!previousMouse.keyboardRightDown && currentMouse.keyboardRightDown);
    if (!virtualButtonPressed ||
        !hostWait_.interrupt(screenContext_.generation)) {
        return false;
    }
    (void)advanceAt(hostTick);
    return true;
}

bool RetailSession::setHostMouseButtonsAt(bool leftDown, bool rightDown,
                                          std::uint64_t hostTick) {
    session_.setHostTick60(hostTick);
    const auto previousMouse = session_.hostMouseState();
    session_.setHostMouseButtons(leftDown, rightDown);
    if (!leftDown && !rightDown) releaseSourceSelectorDrag();
    if (screenContext_.owner() == HostScreenOwner::MushaField &&
        view_.pendingInput == PendingInputKind::MushaField) {
        // WIDMAIN accepts either physical button. The field frame pump
        // samples held buttons/motion; a press also samples immediately.
        const auto& mouse = session_.hostMouseState();
        if (((leftDown && !previousMouse.physicalLeftDown) ||
             (rightDown && !previousMouse.physicalRightDown)) &&
            Pc98MushaDirectionLayout::hitTestSourceCursor(mouse.x, mouse.y) != 0)
            (void)advanceAt(hostTick);
        return true;
    }
    if (hostWait_.kind == PendingHostWaitKind::UserAck)
        session_.setHostTick60(hostTick);
    updateSourceTextWaitCursorAt(hostTick);
    if (hostWait_.kind == PendingHostWaitKind::UserAck &&
        view_.pendingNative == "WAITU") {
        if (pollSourceUserWaitMouse()) (void)advanceAt(hostTick);
        return true;
    }
    if (hostWait_.kind == PendingHostWaitKind::UserAck &&
        (view_.pendingNative == "TXPAUSE" ||
         ((view_.pendingNative == "PTLD" || view_.pendingNative == "PTLA") &&
          session_.lastResult().detail == "WIDDISK MSWWAT button wait"))) {
        const auto& currentMouse = session_.hostMouseState();
        const auto buttons = session_.readDelayedMouseButtons();
        if ((buttons.leftDown || buttons.rightDown) &&
            acknowledgeUserWait(screenContext_.generation)) {
            (void)advanceAt(hostTick);
            return true;
        }
        return previousMouse.leftDown() != currentMouse.leftDown() ||
               previousMouse.rightDown() != currentMouse.rightDown();
    }
    if (hostWait_.kind == PendingHostWaitKind::MouseButton &&
        (view_.pendingNative == "MUSWAT" || view_.pendingNative == "TXF")) {
        const auto& currentMouse = session_.hostMouseState();
        const bool effectiveButtonsChanged =
            previousMouse.leftDown() != currentMouse.leftDown() ||
            previousMouse.rightDown() != currentMouse.rightDown();
        if (effectiveButtonsChanged &&
            hostWait_.interrupt(screenContext_.generation)) {
            (void)advanceAt(hostTick);
            return true;
        }
    }
    if (hostWait_.kind != PendingHostWaitKind::UserAck ||
        view_.pendingNative != "PARC" ||
        session_.lastResult().detail !=
            "PC-98 mouse-button wait (PARC 10)") {
        return false;
    }
    const bool physicalButtonPressed =
        (!previousMouse.physicalLeftDown && leftDown) ||
        (!previousMouse.physicalRightDown && rightDown);
    if (!physicalButtonPressed ||
        !hostWait_.interrupt(screenContext_.generation)) {
        return false;
    }
    (void)advanceAt(hostTick);
    return true;
}

void RetailSession::commitHardBoundary(HostScreenOwner nextBase,
                                       std::uint64_t hostTick) {
    session_.setHostTick60(hostTick);
    session_.clearPendingMushaInput();
    hostWait_.clear();
    observedSourceLoadSerial_ = session_.hostLoadSerial();
    suppressSaveLoadModalUntilClosed_ = false;
    screenContext_.hardBoundary(nextBase);
    battleCallObserved_ = false;
    battleReturnPending_ = false;
    battleScriptsLoadedAtEntry_ = session_.scriptsLoaded();
    observedMushaPresentationSerial_ = session_.mushaPresentationSerial();
    openingFrameGeneration_.reset();
    lastFramePumpTick_.reset();
    lastFramePumpGeneration_ = screenContext_.generation;
    refreshView();
    rehydrateHostWait(hostTick);
}

void RetailSession::rehydrateHostWait(std::uint64_t hostTick) {
    if (view_.pendingHostWait == PendingHostWaitKind::None) return;
    hostWait_ = HostWaitState{view_.pendingHostWait,
                              screenContext_.generation,
                              hostTick,
                              view_.pendingWaitTicks,
                              false};
    // Restore phase/cycle, not a raw-button shortcut. The first frame
    // samples the same delayed mouse channel as a newly entered MSWWAT.
    updateSourceTextWaitCursorAt(hostTick);
}

void RetailSession::updateSourceTextWaitCursorAt(std::uint64_t hostTick) {
    const bool txPauseIsWaiting =
        view_.pendingNative == "TXPAUSE" &&
        (hostWait_.kind == PendingHostWaitKind::UserAck ||
         view_.pendingHostWait == PendingHostWaitKind::UserAck);
    const bool diskErrorIsWaiting =
        (view_.pendingNative == "PTLD" || view_.pendingNative == "PTLA") &&
        session_.lastResult().detail == "WIDDISK MSWWAT button wait" &&
        (hostWait_.kind == PendingHostWaitKind::UserAck ||
         view_.pendingHostWait == PendingHostWaitKind::UserAck);
    if (hostWait_.acknowledged || (!txPauseIsWaiting && !diskErrorIsWaiting)) {
        session_.setHostNumericVariable("PM2_MSWWAT_ACTIVE", 0);
        session_.setHostNumericVariable("PM2_MSWWAT_TICK_IN_CYCLE", 0);
        return;
    }

    (void)hostTick;
    auto remaining = session_.runtime().variable("PM2_VSYNC_MAIN_REMAINING");
    if (session_.runtime().variable("PM2_MSWWAT_ACTIVE") == 0) {
        // VMUSCR2::MSWWAT calls TMVCNT before arming VSYNCC.
        session_.resumeSourceTimer();
        remaining = 20;
    } else if (remaining == 0) {
        const int phase = session_.runtime().variable("PM2_MSWWAT_PHASE") != 0;
        session_.setHostNumericVariable("PM2_MSWWAT_PHASE", phase ? 0 : 1);
        remaining = 20;
    }
    session_.setHostNumericVariable("PM2_MSWWAT_ACTIVE", 1);
    session_.setHostNumericVariable("PM2_MSWWAT_TICK_IN_CYCLE", 20 - std::clamp(remaining, 0, 20));
    // Foreground polling consumes the real VSYNCC word and re-arms only on
    // entry/expiration; F3 may shorten a blink, but never acknowledges it.
    session_.setHostNumericVariable("PM2_VSYNC_MAIN_REMAINING", remaining);
    session_.setHostNumericVariable("PM2_VSYNC_MAIN_ACTIVE", remaining != 0);
}

std::pair<int, int> RetailSession::sourceTextWaitCursorOrigin() const noexcept {
    if ((view_.pendingNative == "PTLD" || view_.pendingNative == "PTLA") &&
        session_.lastResult().detail == "WIDDISK MSWWAT button wait") {
        // WIDDISK.ASM defaults to origin (17,175), size (46,58):
        // WIDDISK_WAIT places the 32x12 cursor at (38,225).
        return {38, 225};
    }
    const int type = view_.text.currentWindow;
    if (type <= 0 ||
        type >= static_cast<int>(view_.text.wids.size())) {
        return {-1, -1};
    }
    const auto& window = view_.text.wids[static_cast<std::size_t>(type)];
    return {window.x + window.width / 2 - 2,
            window.y + window.height - 8};
}

bool RetailSession::setMainMenuCursor(std::int32_t selection) {
    if (view_.pendingInput != PendingInputKind::MainMenu ||
        selection < -1 ||
        selection >= static_cast<std::int32_t>(view_.command.entries.size()) ||
        (selection >= 0 &&
         !view_.command.entries[static_cast<std::size_t>(selection)].enabled)) {
        return false;
    }
    session_.setMainMenuCursor(selection);
    view_.command.selected = selection;
    view_.background = session_.videoState().displaySurfaceSnapshot();
    return true;
}

bool RetailSession::setItemSelectorFocus(int selection) {
    if(view_.pendingInput!=PendingInputKind::Dialog || view_.pendingItemSelectorType<1 || view_.pendingItemSelectorType>4)return false;
    if (session_.itemPageReleasePending() ||
        session_.runtime().variable("PM2_WIDMULT_BLINK_PHASE") != 0) return false;
    session_.setItemSelectorFocus(selection);
    view_.background=session_.videoState().displaySurfaceSnapshot();
    return true;
}

bool RetailSession::setItemSelectorPointerFocus(int card,int page,int function,int cancel) {
    if(view_.pendingInput!=PendingInputKind::Dialog || view_.pendingItemSelectorType<1 || view_.pendingItemSelectorType>4 ||
       session_.itemPageReleasePending() || session_.runtime().variable("PM2_WIDMULT_BLINK_PHASE")!=0)return false;
    session_.setItemSelectorPointerFocus(card,page,function,cancel);
    view_.background=session_.videoState().displaySurfaceSnapshot();
    return true;
}

bool RetailSession::setDiskSelectorFocus(int selection) {
    if(view_.pendingInput!=PendingInputKind::SaveLoad)return false;
    session_.setDiskSelectorFocus(selection);
    view_.disk.cursorSelection=session_.runtime().variable("PM2_DISK_CURSOR_SELECTION");
    view_.background=session_.videoState().displaySurfaceSnapshot();return true;
}

bool RetailSession::setSourceDialogFocus(int selection) {
    const bool active = view_.pendingInput == PendingInputKind::Dialog &&
        view_.sourceSelectorOrigin && view_.sourceSelectorTextRasterized &&
        session_.runtime().variable("PM2_SLCT_FRAME_ACTIVE") != 0 &&
        view_.sourceSelectorOrigin->domain == Pc98CoordinateDomain::Selector &&
        (view_.pendingNative == "SLCT" || view_.pendingNative == "SLCTX" ||
         view_.pendingNative == "WWMUSYA");
    if (!active) {
        sourceDialogFocusedOption_ = -1;
        return false;
    }
    if (selection < -1 ||
        selection >= static_cast<int>(view_.pendingOptions.size())) {
        return false;
    }
    if (!view_.sourceSelectorFocusLive) {
        // The live input owner takes responsibility for the XOR operation.
        session_.setHostNumericVariable("PM2_SLCT_FOCUS_LIVE", 1);
        session_.setHostNumericVariable("PM2_SLCT_FOCUS", -1);
        view_.sourceSelectorFocusLive = true;
        sourceDialogFocusedOption_ = -1;
    }
    if (selection == sourceDialogFocusedOption_) return true;

    int widthBytes = Pc98SelectorLayout::minimumOptionWidthBytes;
    for (const auto& option : view_.pendingOptions) {
        widthBytes = std::max(widthBytes, static_cast<int>(option.size()));
    }
    const auto selectionRect = [&](int option) -> std::optional<Pc98ByteRect> {
        if (option < 0) return std::nullopt;
        const auto origin = Pc98SelectorLayout::optionOrigin(
            *view_.sourceSelectorOrigin, option);
        if (origin.xBytes < 0 || origin.yScanline < 0) return std::nullopt;
        return Pc98ByteRect{
            Pc98ByteX{static_cast<unsigned>(origin.xBytes)},
            static_cast<unsigned>(origin.yScanline),
            static_cast<unsigned>(widthBytes), 19U};
    };
    // This is a PC-98-only engine. RPGOPEN records whether the frame was
    // drawn on both physical pages; MFLAG_MY is not a PM-BASIC variable.
    // XBOXON/OFF must update both pages for that frame.
    const bool bothPages = session_.runtime().variable("PM2_SLCT_FRAME_TWO_SIDE") != 0;
    (void)session_.updateSourceSelectorFocus(
        selectionRect(sourceDialogFocusedOption_), selectionRect(selection),
        bothPages);
    sourceDialogFocusedOption_ = selection;
    session_.setHostNumericVariable("PM2_SLCT_FOCUS", selection);
    view_.sourceSelectorFocusedOption = selection;
    view_.background = session_.videoState().displaySurfaceSnapshot();
    return true;
}

// WIDSLCT WINDOW_MENUBAR: MSCMOV returns graph-byte X (ADJUSR),
// scanline Y. Retain the previous mouse sample even when clamping a move.
// Only ordinary selectors have a drag path; RPGREAD does not call it.
bool RetailSession::handleSourceSelectorDrag(int pixelX, int y, bool press,
                                             std::uint64_t hostTick) {
    const auto& mouse = session_.hostMouseState();
    const bool eligible = (screenContext_.ownsRetail() ||
        screenContext_.owner() == HostScreenOwner::Battle ||
        (screenContext_.owner() == HostScreenOwner::Modal &&
         screenContext_.modal == HostScreenModal::SaveLoad)) &&
        view_.pendingInput == PendingInputKind::Dialog &&
        (view_.pendingNative == "SLCT" || view_.pendingNative == "SLCTX") &&
        view_.sourceSelectorOrigin &&
        session_.runtime().variable("PM2_SLCT_FRAME_ACTIVE") != 0;
    if (!eligible) { sourceSelectorDragging_ = false; return false; }
    if (sourceSelectorDragging_ && !mouse.physicalLeftDown && !mouse.physicalRightDown) {
        sourceSelectorDragging_ = false;
        return false;
    }
    if (pixelX < 0 || y < 0 || pixelX >= 640 || y >= 400)
        return sourceSelectorDragging_;
    const int x = pixelX / 8;
    const auto origin = *view_.sourceSelectorOrigin;
    int width = Pc98SelectorLayout::minimumOptionWidthBytes;
    for (const auto& option : view_.pendingOptions)
        width = std::max(width, static_cast<int>(option.size()));
    if (!sourceSelectorDragging_) {
        // WINDOW_SELECT invokes WINDOW_MENUBAR on left press. The upper
        // menu edges are inclusive, unlike the selection word hit boxes.
        const bool insideMenu = x >= origin.x && x <= origin.x + width &&
            y >= origin.y && y <= origin.y + Pc98SelectorLayout::textOffsetYScanlines - 1;
        // WIDBAR_BTN changes only its flag on PC-98 (both art routines RET).
        if (!press) session_.setHostNumericVariable("WIDMNUBER_FLAG", insideMenu ? 1 : 0);
        if (!press || !mouse.physicalLeftDown || !insideMenu) return false;
        (void)setSourceDialogFocus(-1);
        sourceSelectorDragging_ = true;
        sourceSelectorDragX_ = x;
        sourceSelectorDragY_ = y;
        return true;
    }
    const int dx = x - sourceSelectorDragX_, dy = y - sourceSelectorDragY_;
    sourceSelectorDragX_ = x;
    sourceSelectorDragY_ = y;
    if (dx == 0 && dy == 0) return true;
    const int height = static_cast<int>(view_.pendingOptions.size()) *
        Pc98SelectorLayout::rowStepScanlines +
        Pc98SelectorLayout::windowBottomMarginScanlines + 16;
    const int nextX = std::clamp(origin.x + dx, 0, std::max(0, 80 - width - 2));
    const int nextY = std::clamp(origin.y + dy, 0, std::max(0, 400 - height));
    if (nextX == origin.x && nextY == origin.y) return true;
    session_.setHostNumericVariable("PM2_SLCT_MOVE_X", nextX);
    session_.setHostNumericVariable("PM2_SLCT_MOVE_Y", nextY);
    session_.setHostNumericVariable("PM2_SLCT_RELOCATE", 1);
    (void)advanceAt(hostTick);
    return true;
}

bool RetailSession::submitSelection(std::int32_t selection) {
    return submitSelectionAt(selection, defaultHostTick60());
}

bool RetailSession::submitSelectionAt(std::int32_t selection, std::uint64_t hostTick) {
    if (sourceSelectorDragging_) return false;
    if (view_.pendingInput == PendingInputKind::MainMenu) {
        if (selection < 0 || selection >= static_cast<int>(view_.command.entries.size()) ||
            !view_.command.entries[static_cast<std::size_t>(selection)].enabled) return false;
        session_.setMenuSelection(selection);
    } else if (view_.pendingInput == PendingInputKind::Dialog ||
               view_.pendingInput == PendingInputKind::SaveLoad) {
        if ((view_.pendingNative == "SLCT" || view_.pendingNative == "SLCTX" ||
             view_.pendingNative == "WWMUSYA") &&
            (selection < -1 || selection >= view_.pendingOptionCount ||
             (selection == -1 && (view_.pendingNative == "SLCTX" ||
              session_.runtime().variable("FLAG_LEFT_BOTTON_DISABLE") != 0)))) return false;
        if (view_.pendingInput == PendingInputKind::SaveLoad &&
            selection != -1 && (selection < 1 || selection > 10 + view_.disk.sideMenuLines)) return false;
        if (view_.pendingItemSelectorType >= 1 && view_.pendingItemSelectorType <= 4) {
            if (session_.itemPageReleasePending() ||
                session_.runtime().variable("PM2_WIDMULT_BLINK_PHASE") != 0) return false;
            const int capacity = view_.pendingItemSelectorType == 1 ? 12 :
                                 view_.pendingItemSelectorType == 4 ? 10 : 16;
            const int base = view_.item.page * capacity;
            const bool extension = view_.item.functionEnabled && (selection == -2 || selection == -3);
            const bool visible = selection >= base && selection < std::min(base + capacity, view_.pendingOptionCount);
            if (selection != -1 && !extension && !visible) return false;
            if (visible) session_.armItemSelectorConfirmation();
        }
        (void)setSourceDialogFocus(-1);
        session_.setDialogSelection(selection);
    } else {
        return false;
    }
    return advanceAt(hostTick);
}

bool RetailSession::setItemSelectorPageAt(int page) {
    if (!screenContext_.ownsRetail() ||
        view_.pendingInput != PendingInputKind::Dialog ||
        view_.pendingItemSelectorType < 1 || view_.pendingItemSelectorType > 4 ||
        (view_.pendingNative != "ITEMSLCT" && view_.pendingNative != "ITEMST") ||
        !session_.setItemSelectorPage(page)) {
        return false;
    }
    refreshView();
    return true;
}

bool RetailSession::submitNewGameSetupMouseAt(Pc98NameInMouseInput input,
                                              std::uint64_t hostTick) {
    if (!screenContext_.ownsRetail() ||
        view_.pendingInput != PendingInputKind::NewGameSetup ||
        !session_.submitNewGameSetupMouse(input)) {
        return false;
    }
    return advanceAt(hostTick);
}

bool RetailSession::submitMushaInputAt(MushaInputFrame input,
                                       std::uint64_t generation,
                                       std::uint64_t hostTick) {
    if (!screenContext_.ownsRetail() ||
        generation != screenContext_.generation ||
        view_.pendingInput != PendingInputKind::MushaField) {
        return false;
    }
    session_.submitMushaInput(input);
    (void)advanceAt(hostTick);
    return true;
}

} // namespace pm2
