#pragma once

#include "pm2/game_state_view.hpp"
#include "pm2/host_screen_context.hpp"
#include "pm2/host_wait.hpp"
#include "pm2/pc98_resource_catalog.hpp"
#include "pm2/pc98_script_session.hpp"
#include "pm2/script_provider.hpp"

#include <filesystem>
#include <optional>
#include <string>
#include <utility>

namespace pm2 {

enum class RetailProgressKind {
    Choice,
    UserAcknowledgement,
    KeyboardWait,
    MouseButtonWait,
    TimedWait,
    MushaFieldInput,
    MushaFieldEffect,
    BudgetContinuation,
    Finished,
    Fault,
    UnclassifiedYield,
};

struct RetailProgressState {
    RetailProgressKind kind{RetailProgressKind::Finished};
    std::string sourceScript;
    std::string nativeName;
    std::string detail;
    std::optional<PmSourceLocation> sourceLocation;
};

class RetailSession {
public:
    explicit RetailSession(std::filesystem::path pc98Root);

    bool startNewGame();
    bool startNewGameAt(std::uint64_t hostTick);
    bool startInteractiveNewGameAt(std::uint64_t hostTick);
    bool startFromTitleAt(std::uint64_t hostTick);
    bool startLoadGame();
    bool startLoadGameAt(std::uint64_t hostTick);
    bool advance(std::size_t maxSteps = 250000);
    bool advanceAt(std::uint64_t hostTick, std::size_t maxSteps = 250000);
    // One automatic VM continuation per host tick. Input and acknowledgement
    // yields remain owned by the source UI and are never submitted here.
    bool pumpFrameAt(std::uint64_t hostTick, std::size_t maxSteps = 250000);
    // SDL frontends opt in; headless source/IRQ audits retain their original clock.
    void enableOpeningPresentationSync() noexcept {
        openingPresentationSync_ = true;
        session_.setOpeningPresentationSync(true);
    }
    [[nodiscard]] bool openingFrameAwaitingPresentation() const noexcept {
        return openingFrameGeneration_ && *openingFrameGeneration_ == screenContext_.generation;
    }
    // Call only after the current retail frame has actually been submitted.
    void notifyFramePresented() noexcept { openingFrameGeneration_.reset(); }
    [[nodiscard]] RetailProgressState progress() const;
    // A completed retail-owned session is terminal; a cancelled startup load
    // returns ownership to the shell and is not an application exit.
    [[nodiscard]] bool shouldExitApplication() const {
        return screenContext_.ownsRetailRuntime() &&
               progress().kind == RetailProgressKind::Finished;
    }
    bool acknowledgeUserWait(std::uint64_t generation);
    bool requestOpeningSkip() noexcept;
    // Applies a live host-key transition and immediately resumes a matching
    // source PARC(4) timer/key wait for PLUS or ESC.
    bool setHostKeyPressedAt(Pc98HostKey key, bool pressed,
                             std::uint64_t hostTick);
    // Applies physical mouse-button state and resumes a matching source
    // PARC(10) wait on a new left or right button press.
    bool setHostMouseButtonsAt(bool leftDown, bool rightDown,
                               std::uint64_t hostTick);
    bool submitSelection(std::int32_t selection);
    bool submitSelectionAt(std::int32_t selection, std::uint64_t hostTick);
    bool setItemSelectorPageAt(int page);
    bool submitNewGameSetupMouseAt(Pc98NameInMouseInput input,
                                   std::uint64_t hostTick);
    bool setMainMenuCursor(std::int32_t selection);
    bool setItemSelectorFocus(int selection);
    bool setItemSelectorPointerFocus(int card, int page, int function, int cancel);
    bool setDiskSelectorFocus(int selection);
    // Apply the source WIDSLCT selection inversion to the live PC-98 page
    // while a source-rasterized ordinary or RPG selector is active.
    bool setSourceDialogFocus(int selection);
    bool handleSourceSelectorDrag(int pixelX, int y, bool press, std::uint64_t hostTick);
    void releaseSourceSelectorDrag() noexcept { sourceSelectorDragging_ = false; }
    [[nodiscard]] bool sourceSelectorDragging() const noexcept { return sourceSelectorDragging_; }
    bool submitMushaInputAt(MushaInputFrame input, std::uint64_t generation,
                            std::uint64_t hostTick);

    const PM2GameStateView& view() const noexcept { return view_; }
    const Pc98ScriptSession& session() const noexcept { return session_; }
    Pc98ScriptSession& session() noexcept { return session_; }
    const HostScreenContext& screenContext() const noexcept { return screenContext_; }
    const HostWaitState& hostWait() const noexcept { return hostWait_; }
    [[nodiscard]] bool stopRequested() const noexcept { return stopRequested_; }
    // The host pointer uses source art, but its lifecycle is only projected
    // from source waits and active high-level input surfaces; low-level VRAM
    // save/restore remains outside this host overlay.
    [[nodiscard]] bool sourceMouseCursorVisible() const noexcept {
        const bool active = session_.runtime().variable("PM2_SOURCE_MOUSE_CURSOR_ACTIVE") != 0;
        // In RPG direction mode MSCSTS/MUSFLG owns pointer visibility.
        if (session_.runtime().variable("FLAG_DIRSL_OPEN") != 0 &&
            (view_.pendingInput == PendingInputKind::MushaField ||
             view_.pendingInput == PendingInputKind::None))
            return active;
        return active || view_.pendingInput != PendingInputKind::None;
    }
    [[nodiscard]] bool sourceTextWaitCursorVisible() const noexcept {
        const auto& last = session_.lastResult();
        const bool textPauseWait = view_.pendingNative == "TXPAUSE" &&
            hostWait_.kind == PendingHostWaitKind::UserAck;
        const bool diskErrorWait =
            (view_.pendingNative == "PTLD" || view_.pendingNative == "PTLA") &&
            last.detail == "WIDDISK MSWWAT button wait" &&
            hostWait_.kind == PendingHostWaitKind::UserAck;
        return (textPauseWait || diskErrorWait) &&
               session_.runtime().variable("PM2_MSWWAT_ACTIVE") != 0;
    }
    [[nodiscard]] bool sourceTextWaitCursorOn() const noexcept {
        return session_.runtime().variable("PM2_MSWWAT_PHASE") != 0;
    }
    [[nodiscard]] std::pair<int, int> sourceTextWaitCursorOrigin() const noexcept;
    const Pc98VisualCatalog& visualCatalog() const noexcept { return visualCatalog_; }
    void enterShellPresentation() noexcept { screenContext_.returnToShell(); }
    void enterRetailPresentation() noexcept { screenContext_.beginRetailSession(); }
    void openModal(HostScreenModal modal) noexcept { screenContext_.openModal(modal); }
    void closeModal() noexcept { screenContext_.closeModal(); }

private:
    // The verified PC-98 MZ is optional for source-only development roots.
    // When present, install its relocated RAM/CPU/DATA/PALET into the live
    // session immediately after each source boot, not in a detached fixture.
    bool consumePlatformStartupYield();
    void rehydrateHostWait(std::uint64_t hostTick);
    void refreshView();
    void synchronizeBattleOwner();
    bool hostWaitReadyAt(std::uint64_t hostTick) const noexcept;
    void updateSourceTextWaitCursorAt(std::uint64_t hostTick);
    bool pollSourceUserWaitMouse();
    bool interruptClearedSourceTimer();
    void commitHardBoundary(HostScreenOwner nextBase, std::uint64_t hostTick);

    std::filesystem::path pc98Root_;
    ScriptProvider provider_;
    Pc98VisualCatalog visualCatalog_;
    Pc98ScriptSession session_;
    PM2GameStateView view_{};
    HostScreenContext screenContext_{};
    HostWaitState hostWait_{};
    bool stopRequested_{};
    std::optional<std::int32_t> startupChoice_;
    std::uint64_t observedSourceLoadSerial_{};
    bool suppressSaveLoadModalUntilClosed_{};
    int sourceDialogFocusedOption_{-1};
    bool sourceSelectorDragging_{};
    int sourceSelectorDragX_{};
    int sourceSelectorDragY_{};
    bool battleCallObserved_{};
    bool battleReturnPending_{};
    std::size_t battleScriptsLoadedAtEntry_{};
    std::uint64_t observedMushaPresentationSerial_{};
    bool openingPresentationSync_{};
    std::optional<std::uint64_t> openingFrameGeneration_;
    std::optional<std::uint64_t> lastFramePumpTick_;
    std::uint64_t lastFramePumpGeneration_{};
};

} // namespace pm2
