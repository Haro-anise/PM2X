#pragma once

#include "pm2/pc98_child_runtime.hpp"
#include "pm2/pc98_guest_buffers.hpp"
#include "pm2/pc98_retail_rng.hpp"
#include "pm2/audio.hpp"
#include "pm2/musha_runtime.hpp"
#include "pm2/wwmusha_adapter.hpp"
#include "pm2/pc98_save.hpp"
#include "pm2/pc98_graphics_recorder.hpp"
#include "pm2/pmbasic_runtime.hpp"
#include "pm2/pt1.hpp"
#include "pm2/pc98_resource_catalog.hpp"
#include "pm2/pc98_video_state.hpp"
#include "pm2/pc98_video_commands.hpp"
#include "pm2/pc98_video_effects.hpp"
#include "pm2/pc98_tick_scheduler.hpp"
#include "pm2/pc98_host_input.hpp"
#include "pm2/script_provider.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <filesystem>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

namespace pm2 {

struct Pc98GlyphAtlas;

enum class ScriptTextEventKind {
    WindowOpen,
    WindowClose,
    WindowLine,
    WindowClear,
    Pause,
    VisualText,
    GuardianStarIcon,
};

struct ScriptTextEvent {
    ScriptTextEventKind kind{ScriptTextEventKind::WindowLine};
    PmSourceLocation location;
    int windowType{};
    // Original PC-98 sessions retain Shift-JIS bytes.  DOS-K sessions retain
    // their original Johab bytes.  Conversion is a renderer/tool concern.
    std::string text;
};

std::string toString(ScriptTextEventKind kind);

// Source-backed TXGIRL/TXGIRK filename mapping. Expression 0..18 maps
// A..S; canonical daughter ages 10..13 use FACE10*, 14..17 use FACE14*.
// Invalid host inputs fail closed instead of indexing beyond the retail tables.
std::string daughterFaceResourceName(std::int32_t expression, std::int32_t age);

struct RetailTextWidState {
    bool open{};
    int x{};
    int y{};
    int width{};
    int height{};
    int facePosition{};
    // WIDTEXT's computed face destination (x is a PC-98 VRAM byte
    // coordinate; y is a scanline). TXFACE consumes these values through
    // WINDOW_XF/WINDOW_YF, not the TXFACE call's register arguments.
    int faceXBytes{};
    int faceY{};
    int faceWidthBytes{};
    int faceHeight{};
    bool faceBackup{};
    bool sourceRasterized{};
    // WIDTEXT.ASM TEXT_STYLE cursor position. x is in PC-98 graph byte
    // columns; y and lineStep are scanlines. TXLC updates the cursor
    // independently from the frame and face anchors.
    int textXBytes{};
    int textY{};
    int lineStep{};
    int columns{};
    int rows{};
    int scrollWidthBytes{};
    int scrollHeight{};
    int scrollLength{};
    int glyphColorIndex{15};
    int backgroundColorStyle{};
    bool clearActive{};
    int clearXBytes{};
    int clearY{};
    std::string text;
};

struct RetailTextState {
    int currentWindow{1};
    // TXTSZ selects the parser text-buffer capacity.  It is independent from
    // the WIDTEXT/TALKER VTXSIZ glyph style below.
    int bufferSizeMode{};
    int bufferCapacity{65500};
    int glyphSizeMode{};
    int glyphWidth{16};
    int glyphHeight{16};
    bool visualCaptureActive{};
    int eventCount{};
    std::string visualText;
    std::string lastText;
    std::string lastSourceScript;
    int lastSourceLine{};
    std::array<RetailTextWidState, 20> wids{};
};

struct RetailDiskSlotState {
    bool occupied{};
    bool displayed{};
    int year{};
    int month{};
    int weekday{};
    int day{};
    // The source DSKTOOL receives the exact 40-byte FFDISK(3) name buffer:
    // daughter[18], NUL word, family[18], NUL word.
    std::string nameBuffer;
    std::string message;
};

struct RetailDiskState {
    bool childLoaded{};
    bool open{};
    int sideMenuLines{};
    int lastOperation{};
    int lastSlot{};
    int lastResult{};
    int lastSelection{-1};
    int floppySkipped{};
    int selectedDisk{};
    int selectedDrive{-1};
    std::array<std::string, 3> headers{};
    std::array<RetailDiskSlotState, 10> slots{};
    std::string sideMessage;
    std::array<std::string,10> extraSideMessages{};
    int cursorSelection{-1};
    const std::string& sideMessageAt(int slot) const { return slot==11 ? sideMessage : extraSideMessages.at(slot-12); }
};

// TXFACE is the source WID_TEXT_FACE -> WIDFACE -> PT_FACE path. Keep the
// decoded face as a separate indexed layer so the existing compositor can
// apply the retail palette and PT1 mask semantics after PTBK.
struct RetailFaceState {
    bool active{};
    bool sourceRasterized{};
    int windowType{};
    int bank{5};
    int record{-1};
    int destinationXBytes{};
    int destinationY{};
    int sourceXBytes{};
    int sourceY{};
    int width{};
    int height{};
    int compositionMode{}; // C1PATOPE: 0=normal, 1=OR (TXFACE uses 0).
    int layer{1};           // background first, face second.
    bool maskApplied{};
    bool paletteApplied{};
    std::string resource;
    std::string sourceScript;
    std::size_t sourceLine{};
    std::vector<std::uint8_t> indexedPixels;
    std::vector<std::uint8_t> alpha;
};

struct RetailGirlState {
    bool active{};
    int operation{};
    int age{};
    int body{};
    int face{};
    int breast{};
    int dress{};
    int damage{};
    int width{640};
    int height{400};
    std::string bodyResource;
    std::string faceResource;
    std::string breastResource;
    std::string dressResource;
    std::string sourceScript;
    std::size_t sourceLine{};
    std::vector<std::uint8_t> indexedPixels;
    std::vector<std::uint8_t> alpha;
};

// WWIVENT/WIDIVENT rasterizes its source frame and image into the selected
// PC-98 page. Saved opens retain the source PTGT region for close-time restore.
// X is stored in PC-98 byte columns; Y is in scanlines.
struct RetailEventState {
    bool active{};
    int operation{};
    int windowType{};
    int saveBank{};
    int diskBank{};
    int xBytes{10};
    int y{200};
    int widthBytes{25};
    int height{128};
    int record{-1};
    int backupBank{-1};
    int backupRecord{-1};
    int backupXBytes{};
    int backupY{};
    int backupWidthBytes{};
    int backupHeight{};
    bool hasBackup{};
    bool sourceRasterized{};
    std::string resource;
    std::string sourceScript;
    std::size_t sourceLine{};
    std::vector<std::uint8_t> indexedPixels;
    std::vector<std::uint8_t> alpha;
};

// WIDANIME owns a private 640x400 work page plus a visible window-sized
// presentation. Retail scripts reset the work page from a loaded background
// with op4, draw C1PAT records into it with op7/op13, and publish only the
// selected crop with op5. Keep this separate from the room/background page so
// animation close/restore never corrupts the canonical presentation beneath.
struct RetailAnimeState {
    bool active{};
    bool sourceRasterized{};
    int operation{};
    int windowType{};
    int openedWindowType{};
    int bank{};
    int xBytes{4};
    int y{200};
    int widthBytes{40};
    int height{128};
    int cropXBytes{};
    int cropY{};
    int cropWidthBytes{40};
    int cropHeight{128};
    int lastPatternXBytes{};
    int lastPatternY{};
    int lastPatternRecord{-1};
    int presentModifier{};
    std::string backgroundResource;
    std::string sourceScript;
    std::size_t sourceLine{};
    std::vector<std::uint8_t> basePixels;
    std::vector<std::uint8_t> baseAlpha;
    std::vector<std::uint8_t> workingPixels;
    std::vector<std::uint8_t> workingAlpha;
    std::vector<std::uint8_t> presentedPixels;
    std::vector<std::uint8_t> presentedAlpha;
};


struct RetailEffectState {
    bool active{};
    int operation{};
    int kind{}; // 0=none, 1=dark/black, 2=light/white, 3=colour wash
    int level{}; // 0..255 terminal blend strength
    int color{};
    int arg1{};
    int arg2{};
    int arg3{};
    std::string sourceScript;
    std::size_t sourceLine{};
};

// This EFC is already rendered by live PC-98 GDC palette-register writes.
// Renderers must not apply a second post-compose RGB overlay for this kind.
inline constexpr int kPc98PaletteRegisterEffectKind = 3;


struct RetailItemEntry {
    int sourceIndex{};
    int icon{};
    int gold{};
    std::string name;
    std::string help;
    int value1{};
    std::string text2;
    int value2{};
    bool selected{};
};

struct RetailTournamentState {
    bool active{};
    int operation{};
    int round{};
    int groupCount{};
    int currentGroup{};
    int lastResultSide{};
    // Tournament slots are 1-based in the source. Array index N-1 stores slot N.
    std::array<int, 16> entryCharacters{};
    std::array<std::string, 16> entryNames{};
    std::array<int, 8> leftSlots{};
    std::array<int, 8> rightSlots{};
    std::array<int, 8> winners{};
    // Source result flags are keyed by tournament entry slot and use 1=winner, 2=loser.
    std::array<int, 16> entryResults{};
    int lastLeftSlot{};
    int lastRightSlot{};
    int lastLeftCharacter{};
    int lastRightCharacter{};
};

// WIDMULT2N/BACK_S_LOAD leaves exactly one drawn item visible until
// WIDMULT2NCLEAR. This is transient presentation, not gameplay inventory.
struct RetailSelectedItemBacking {
    bool active{};
    int type{};
    int selectedIndex{-1};
    int sourceCount{};
    int page{};
    RetailItemEntry entry;
};

struct RetailItemPresentationState {
    bool active{};
    int operation{};
    int type{};
    int xBytes{4};
    int y{200};
    int widthBytes{19};
    int height{62};
    int count{};
    int page{};
    int pageCount{};
    bool cancelEnabled{true};
    bool functionEnabled{};
    bool pageEnabled{};
    int selected{-1};
    std::string sourceScript;
    std::size_t sourceLine{};
    std::vector<RetailItemEntry> entries;
    RetailSelectedItemBacking selectedBacking;
};

struct RetailGraphRecordState {
    std::string label;
    std::string valueText;
    std::string itemText;
    int style{};
    int value{};
    bool iconSourceRasterized{};
    bool textSourceRasterized{};
    // WID_FRAME_G_PPARA numeric MGXPRN ink is independent of VTX name glyphs.
    bool valueSourceRasterized{};
};

struct RetailGraphWidState {
    bool active{};
    int kind{};
    int windowType{};
    int handle{};
    int xBytes{};
    int y{};
    std::vector<RetailGraphRecordState> records;
    bool sourceRasterized{};
    // Separate from sourceRasterized (which tracks the bar ink).
    bool frameSourceRasterized{};
};

struct RetailGraphNameState {
    bool active{};
    int xBytes{};
    int y{};
    int color{15};
    int size{};
    int windowType{};
    int handle{};
    std::string text;
    bool sourceRasterized{};
};

struct RetailGraphPresentationState {
    bool pageOpen{};
    int lastWindowType{};
    int lastWindowHandle{};
    int saveBank{};
    RetailGraphNameState name;
    // GR_F(3/6) paints names at native IGRP_X/IGRP_Y locations. A retail
    // battle paints both combatant names before opening its stat windows.
    std::vector<RetailGraphNameState> names;
    std::array<RetailGraphWidState, 33> wids{};
};

struct RetailCommandEntryState {
    int commandId{};
    int iconId{-1}; // Source icon mapping is not yet proven; never guess it.
    bool enabled{true};
    std::string label; // PC-98 encoded source label, not UTF-8 UI copy.
};

struct RetailCommandPresentationState {
    bool active{};
    int selected{};
    std::array<RetailCommandEntryState, 9> entries{};
};

struct RetailScheduleIconState {
    int firstDay{};
    int lastDay{};
    int icon{};
};

struct RetailSchedulePresentationState {
    bool active{};
    int startDay{};
    int startWeek{};
    int endDay{};
    int month{};
    int year{};
    std::vector<RetailScheduleIconState> icons;
};

// A read-only projection of the process-wide variables used by the original
// PM-BASIC game.  This is deliberately named in terms of the retail variable
// groups instead of the temporary SDL menu model: the script session remains
// the source of truth, and later text/graphics layers can consume this same
// snapshot without inventing a second set of stats.
struct RetailCoreState {
    std::string daughterName;
    std::string familyName;

    int year{};
    int month{};
    int day{};
    int weekday{};
    int dayOfYear{};
    int monthEnd{};
    int season{};
    int specialDay{};
    int age{};
    int gold{};

    // The classic scripts store these physical values in hundredths
    // (14800 means 148.00 cm). Keep the raw retail units for the future text
    // formatter instead of rounding them into the temporary SDL model.
    int stature{};
    int weight{};
    int bust{};
    int waist{};
    int hip{};
    int bloodType{};

    // baseParameters: stamina, strength, intelligence, elegance, charm,
    // morality, faith, sensitivity, sensibility.
    std::array<int, 9> baseParameters{};
    int stress{};

    // hiddenRatings: warrior, magic, social, housework.
    std::array<int, 4> hiddenRatings{};

    // technicalParameters and their source-side training accumulators use the
    // order in PARAMETR.ASM/PARACALC.ASM.
    std::array<int, 12> technicalParameters{};
    std::array<int, 12> trainingValues{};
    std::array<int, 12> trainingPrevious{};

    std::array<int, 5> scheduleSections{};
    std::array<int, 5> scheduleWorks{};
    std::array<int, 5> scheduleStartDays{};
    std::array<int, 5> scheduleEndDays{};
    int scheduleCount{};
    int scheduleNow{};
    int scheduleLine{};
    int currentSection{};
    int currentWork{};
    RetailSchedulePresentationState schedule;
    int monthlyEventCount{};

    // Source counter arrays are kept in their retail index space so future
    // text/save layers can consume them without inventing modern categories.
    std::array<int, 32> workCounters{};       // RUN_ARBEIT
    std::array<int, 11> studyCounters{};      // RUN_KITAERU
    std::array<int, 6> vacationCounters{};    // RUN_BACANCE
    std::array<int, 4> talkCounters{};         // RUN_TALK
    std::array<int, 5> martialCounters{};      // RUN_MUSYA
    std::array<int, 6> townCounters{};         // RUN_MACHI
    std::array<int, 5> healthCounters{};       // RUN_KENKOH
    std::array<int, 4> guardianCounters{};     // RUN_SYUGOSEI
    std::array<int, 10> palaceCounters{};     // RUN_OSHIRO
    std::array<int, 5> harvestCounters{};     // RUN_SYUKAKUSAI
    std::array<int, 16> workGradeCounters{};  // GRA_ARBEIT
    std::array<int, 60> monthlyCounters{};    // RUN_MONTH
    // The source allocates twelve relationship slots even though the current
    // retail text mostly uses indices 0..8. Keep the complete block visible.
    std::array<int, 12> socialCounters{};     // S_JINMYAKU
    // E_ETC is declared as 114 words; retail scripts currently use 0..110.
    std::array<int, 114> eventState{};        // E_ETC

    // Lossless maps are the canonical bridge for later text/save layers.
    // The named fields above are stable convenience views; these maps retain
    // source variables that have not yet received a dedicated view.
    std::map<std::string, std::int32_t> numericVariables;
    std::map<std::string, std::string> stringVariables;
    std::map<std::string, std::size_t> fallbackNativeCalls;

    int illnessRate{};
    int runawayRate{};
    int socialNetwork{};
    std::array<int, 3> relationships{}; // prince, father, steward.
    bool illness{};
    bool runaway{};
    bool romance{};

    int girlBody{};
    int girlFace{};
    int girlBreast{};
    int girlDameg{};
    int itemCount{};

    // Logical presentation is projected from the same VM maps as gameplay
    // state, so native text calls, checkpoints, and presentation cannot drift into
    // a second demo-only state owner.
    RetailTextState text;
    RetailDiskState disk;
    RetailBackgroundState background;
    Pc98VideoSnapshot video;
    RetailFaceState face;
    RetailGirlState girl;
    RetailEventState event;
    RetailAnimeState anime;
    RetailEffectState effect;
    RetailAudioState audio;
    RetailItemPresentationState item;
    RetailTournamentState tournament;
    RetailGraphPresentationState graph;
    RetailCommandPresentationState command;
    RetailPaletteState palette;
    // WIDTOUR.ASM ELE_A_1..ELE_A_4 display flags, kept at the end so the
    // existing canonical state projection fields retain their offsets.
    std::array<std::array<std::uint8_t, 16>, 4> tournamentElementAttributes{};
    // Source ARA001 virtual VRAM, exposed separately for copy-contract tests
    // and consumers that need its original 40-byte row pitch.
    RetailBackgroundState virtualBackground;
    bool tournamentSourceRasterized{};
};

struct Pc98NameInMouseInput {
    int xBytes{};
    int yScanline{};
    bool cancel{};
};

// A host-side execution session for the real retail PM-BASIC graph.  It owns
// one VM and replaces a script LOAD with a parsed program containing all
// comma-loaded units, preserving the original process-wide variables and ABI
// registers across those boundaries.
class Pc98ScriptSession {
public:
    explicit Pc98ScriptSession(const ScriptProvider& provider);

    void setSourceAudioCapabilities(SourceAudioCapabilities capabilities) {
        sourceAudioCapabilities_ = std::move(capabilities);
    }

    const SourceAudioCapabilities& sourceAudioCapabilities() const noexcept {
        return sourceAudioCapabilities_;
    }

    const Pc98VideoState& videoState() const noexcept { return video_; }
    // Source XDBG(4) visual or script TEXTBUF diagnostic.
    [[nodiscard]] const std::vector<std::uint8_t>& lastAsmBufferDump() const noexcept {
        return lastAsmBufferDump_;
    }

    // Host opt-in: expose the original developer shop entries without a key chord.
    void setDeveloperShopsEnabled(bool enabled);
    void enableDeveloperShops();
    void start(std::string entry = "START.TXT");
    RuntimeResult step(std::size_t maxSteps = 100000);

    // Keep immutable rendering inputs alive for the session even when the
    // caller passed a temporary catalog or atlas reference.
    void setPc98GlyphAtlas(const Pc98GlyphAtlas* atlas);
    void setPc98VisualCatalog(const Pc98VisualCatalog* catalog);
    void setInteractive(bool enabled) noexcept { interactive_ = enabled; }
    void setOpeningPresentationSync(bool enabled) noexcept { openingPresentationSync_ = enabled; }
    // Offline trace-only, NEVER production/graphics-parity.
    void setLogicOnlyRasterSkipForTesting(bool v) noexcept { logicOnlyRasterSkipForTesting_ = v; }
    void setMenuSelection(std::int32_t selection);
    // WIDCMND's cursor is part of the live source page. The outer retail
    // presenter may change focus while PARC(2,101) remains yielded.
    void setMainMenuCursor(std::int32_t selection);
    void setItemSelectorFocus(int selection);
    void setItemSelectorPointerFocus(int card, int page, int function, int cancel);
    [[nodiscard]] bool itemPageReleasePending() const noexcept { return itemPageReleasePending_; }
    void setDiskSelectorFocus(int selection);
    std::size_t updateSourceSelectorFocus(
        std::optional<Pc98ByteRect> previous,
        std::optional<Pc98ByteRect> next, bool bothPages);
    void armItemSelectorConfirmation();
    void setDialogSelection(std::int32_t selection);
    std::vector<RetailAudioState> takeAudioCommands() {
        auto result = std::move(pendingAudioCommands_);
        pendingAudioCommands_.clear();
        return result;
    }
    std::optional<RetailAudioState> takeAudioRestoreBaseline() {
        auto result = std::move(audioRestoreBaseline_);
        audioRestoreBaseline_.reset();
        return result;
    }
    // Feed the real retail SLCT/SLCTX path a sequence of choices. Entries
    // are consumed in call order; this is the seam the SDL input bridge will
    // use after the visible renderer is connected to this session.
    void setDialogSelectionSequence(std::vector<std::int32_t> selections);
    // Tests can replace the deterministic headless RNG stream with source
    // samples in RANDAM.ASM's 1..200 units. Set after start(); normal sessions
    // continue to use the checked-in retail sample table.
    void setRandomSamplesForTesting(std::vector<std::int32_t> samples);
    // TMVRND/VSYNCR input seam. In production this is the low WORD of the
    // supplied 60 Hz host tick; in headless mode the fallback is zero.
    // This test stream is distinct from injected output random samples.
    void setRetailTimerSeedsForTesting(std::vector<std::uint16_t> seeds);
    // WIDMULT's source PAGE_UP/PAGE_DOWN updates PAGE_CURRENT without
    // returning from ITEMSLCT. Keep that selector-only state in PM-BASIC's
    // published page variable while the native call remains yielded.
    bool setItemSelectorPage(int page);
    // Only the interactive startup route enables the PC-98 NAMEIN child.
    // Headless routes retain their existing deterministic setup defaults.
    bool submitNewGameSetupMouse(Pc98NameInMouseInput input) noexcept;
    // Skip the source NAMEIN first family-name prompt, without committing
    // setup values to the parent state.
    bool submitNewGameSetupSkip() noexcept;
    // One-shot field input for the currently yielded WWMUSYA(3). The
    // adapter consumes it on the next retry; it is host coordination only.
    void submitMushaInput(MushaInputFrame input);
    void clearPendingMushaInput() noexcept;
    // Resume exactly the currently yielded host WAIT native. This is transient
    // host coordination only; it is not serialized as gameplay state.
    bool resumeHostWait(std::string_view nativeName) noexcept;
    // Host keyboard input sets the retail opening script's FLAG_SKIP. The
    // script itself decides where that flag changes its flow.
    void requestScriptSkip() noexcept;
    // Supply the host's monotonic source-IRQ count. Production RetailSession calls
    // this before advancing the VM; direct/headless tests may omit it and keep
    // the deterministic legacy polling fallback.
    void setHostTick60(std::uint64_t tick) noexcept;
    std::optional<std::uint64_t> lastHostTick60() const noexcept { return hostTick60_; }
    void setHostKeyPressed(Pc98HostKey key, bool pressed) noexcept;
    void clearHostKeys() noexcept;
    [[nodiscard]] bool hostKeyPressed(Pc98HostKey key) const noexcept {
        return hostInput_.hostKeyPressed(key);
    }
    [[nodiscard]] Pc98MouseButtons hostPhysicalButtons() const noexcept {
        return hostInput_.hostPhysicalButtons();
    }
    void clearSourceWaitTimers() noexcept;
    void stopSourceTimer() noexcept { tickScheduler_.stop(); }
    void resumeSourceTimer() noexcept { tickScheduler_.resume(); }
    void saveSourceTimerValues() noexcept;
    void loadSourceTimerValues() noexcept;
    std::uint16_t sourceRunCounter() const noexcept { return tickScheduler_.runCounter(); }
    void setHostMousePosition(int x, int y) noexcept;
    void setHostMouseButtons(bool leftDown, bool rightDown) noexcept;
    void setKeyboardMouseEnabled(bool enabled) noexcept;
    [[nodiscard]] bool stopKeyEnabled() const noexcept {
        return hostInput_.stopKeyEnabled();
    }
    [[nodiscard]] bool hostStopKeyPressed() const noexcept {
        return hostInput_.stopKeyPressed();
    }
    [[nodiscard]] const Pc98MouseState& hostMouseState() const noexcept {
        return hostInput_.mouseState();
    }
    [[nodiscard]] Pc98MouseButtons readDelayedMouseButtons() noexcept {
        return hostInput_.readDelayedMouseButtons();
    }
    [[nodiscard]] Pc98MouseButtons readLatchedMouseButtons() noexcept {
        return hostInput_.readLatchedMouseButtons();
    }
    [[nodiscard]] Pc98KeyTenResult readKeyTen() const noexcept {
        return hostInput_.readKeyTen();
    }
    [[nodiscard]] std::uint64_t sourceTickCount() const noexcept {
        return tickScheduler_.tick();
    }
    [[nodiscard]] const std::array<std::uint8_t, 16>& sourceKeyTable() const noexcept {
        return tickScheduler_.keyTable();
    }

    // FFDISK stores F1xx.GNX in this directory.  The default is the detected
    // game directory, matching the installed-disk path used by the retail
    // data; tests and frontends may mount a separate writable save directory.
    void setClassicSaveDirectory(std::filesystem::path directory);

    // Export the same complete stream without resetting or advancing the VM.
    // Unknown bytes from the imported/loaded template are retained.
    bool exportClassicSave(Pc98SaveData& save) const;

    bool active() const noexcept { return active_; }
    std::size_t scriptsLoaded() const noexcept { return scriptsLoaded_; }
    std::size_t totalSteps() const noexcept { return totalSteps_; }
    std::size_t totalNativeCalls() const noexcept { return totalNativeCalls_; }
    const std::string& currentProgram() const noexcept { return currentProgram_; }
    const std::vector<std::string>& loadHistory() const noexcept { return loadHistory_; }
    const std::map<std::string, std::size_t>& fallbackNativeCalls() const noexcept {
        return nativeApi_.fallbackCallCounts();
    }
    const PmBasicRuntime& runtime() const noexcept { return runtime_; }
    // Host input coordination that must survive the next source checkpoint.
    void setHostNumericVariable(std::string name, std::int32_t value);
    [[nodiscard]] Pc98ChildIdentity childIdentity() const noexcept {
        return childRuntime_.identity();
    }
    [[nodiscard]] std::optional<Pc98ChildIdentity>
    pendingChildCallIdentity() const noexcept {
        return childRuntime_.pendingCallIdentity();
    }
    // Read from the real host-owned paragraph-addressed region returned by
    // PARC(3,1). Callers must present the exact ES:DI pair; no host pointers
    // are smuggled into PM-BASIC's 16-bit registers.
    std::optional<std::string> parentVisualTextAt(std::int32_t segment,
                                                   std::int32_t offset) const;
    // Compatibility alias retained for existing presentation callers.
    std::optional<std::string> endingVisualTextAt(std::int32_t segment,
                                                   std::int32_t offset) const {
        return parentVisualTextAt(segment, offset);
    }
    bool hasSourceCall(std::string_view label) const {
        return runtime_.hasActiveLocalCall(program_, label);
    }
    bool inBattleMode() const { return hasSourceCall("BATLE_MODE"); }
    MushaRuntime& mushaRuntime() noexcept { return mushaRuntime_; }
    const MushaRuntime& mushaRuntime() const noexcept { return mushaRuntime_; }
    const RuntimeResult& lastResult() const noexcept { return lastResult_; }
    const Pc98VideoEffectsState& videoEffectsState() const noexcept {
        return videoEffects_.state();
    }
    std::uint64_t hostLoadSerial() const noexcept { return hostLoadSerial_; }
    // Observation of completed source WWMUSYA display/mode commands.
    // Only host checkpoint metadata; never modifies source game state or results.
    std::uint64_t mushaPresentationSerial() const noexcept { return mushaPresentationSerial_; }
    bool mushaPresentationCleared() const {
        return runtime_.variable("PM2_HOST_MUSHA_DISPLAY") == 0;
    }
    Pc98GraphicsCommandRecorder& graphicsRecorder() noexcept {
        return graphicsRecorder_;
    }
    const Pc98GraphicsCommandRecorder& graphicsRecorder() const noexcept {
        return graphicsRecorder_;
    }
    // A presentation bridge calls this after its existing frame output. It
    // only advances shadow ordering metadata and never renders or steps VM.
    std::uint64_t markGraphicsPresented() {
        return graphicsRecorder_.notePresentFence();
    }
    const std::deque<ScriptTextEvent>& textEvents() const noexcept {
        return textEvents_;
    }
    // The DAC changes on source IRQ ticks even while BASIC is suspended.
    const RetailPaletteState& livePalette() const noexcept { return palette_; }
    RetailCoreState snapshot() const;

private:
    friend struct PaletteParityProbe;
    enum class KeyAnyWaitPhase : std::uint8_t {
        None,
        AwaitRelease,
        AwaitPress,
    };

    struct PatternRecord {
        std::size_t fileIndex{};
        std::size_t partIndex{};
    };

    struct PatternBank {
        std::vector<Pt1File> files;
        std::vector<std::string> resources;
        std::vector<PatternRecord> records;
        std::map<std::size_t, CapturedVram> capturedFiles;
        // C25 and older checkpoints embedded PTGT files without live PARTBUF
        // locators. Their saved alpha remains a compatibility projection.
        std::set<std::size_t> legacyCapturedFiles;
        // PTLD/PTCLR replacement creates a new immutable reference revision;
        // PTLA append retains the generation because existing indices survive.
        std::uint64_t generation{};
    };

    struct GraphBarBacking {
        HardwarePage page{HardwarePage::Page0};
        int xPixels{};
        int y{};
        int width{};
        int height{};
        std::vector<std::uint8_t> pixels;
        std::vector<std::uint8_t> alpha;
    };

    struct MainCommandWindowBacking {
        bool active{};
        HardwarePage page{HardwarePage::Page0};
        int xPixels{};
        int y{};
        int width{};
        int height{};
        bool pageActive{};
        int selectedBank{};
        int mode{};
        int record{-1};
        int destinationXBytes{};
        int destinationY{};
        bool fullScreen{};
        std::string resource;
        std::string sourceScript;
        std::size_t sourceLine{};
        std::string drawSourceScript;
        std::size_t drawSourceLine{};
        std::array<bool, 9> enabled{};
        std::vector<std::uint8_t> pixels;
        std::vector<std::uint8_t> alpha;
        // WIDCMND BANK_BAK_CURS: live cursor region, distinct from window backing.
        GraphBarBacking cursor;
        int selected{-2};
    };

    void registerNatives();
    // R15 split of R14's monolithic native registration block.
    // All six methods register on the same nativeApi_, in original order.
    void registerNativesGraph();
    void registerNativesEffects();
    void registerNativesText();
    void registerNativesEditor();
    void registerNativesInputAndMusha();
    void registerNativesGameplay();
    // PLTEFC source palette flags are shared by EFC and WWMUSYA.
    void applyP10Off(PmBasicAbiState& state);
    void applyP10On(PmBasicAbiState& state);
    void activateChildImage(PmBasicAbiState& state, Pc98ChildModule module);
    void observeNativeInvocation(std::string_view name,
                                 const PmBasicAbiState& before,
                                 const PmBasicAbiState& after,
                                 bool handlerResolved) noexcept;
    void initializeTextPresentation();
    void initializeFacePresentation();
    void initializeDiskPresentation();
    void initializePatternPresentation();
    void initializeEventPresentation();
    void initializeAnimePresentation();
    void initializeEffectPresentation();
    void advanceVideoEffectSourceTick() noexcept;
    void importSourceTimerWords() noexcept;
    void projectSourceTimerWords() noexcept;
    void advanceSourceInterrupt() noexcept;
    void advanceSourceMusicInterrupt() noexcept;
    void stageResidentPaletteRecord(PmBasicAbiState& state,
                                    std::int32_t table, std::int32_t record);
    void applyMushaPalette(PmBasicAbiState& state, int record);
    void startMushaPaletteTransition(PmBasicAbiState& state, int from, int to);
    void advanceMushaPaletteTransition() noexcept;
    void stopMushaPaletteTransition() noexcept;
    void stopInterruptEfcPaletteTransition() noexcept;
    // Pull actual CRTSKP WORDs from the PM-BASIC guest DATA image before
    // source C1PLSET/C1PLPSET. This is not a host-only mask.
    void syncSourcePaletteSkipWords() noexcept;
    void commitEfcPalettePhase() noexcept;
    void commitSourcePalettePhase(Pc98EfcSelector selector, int phase,
                                  const Pc98HsbPalette& palette) noexcept;
    void commitSourcePaletteTable(const Pc98PaletteTable& table) noexcept;
    void prepareInterruptEfcPaletteTransition() noexcept;
    void advanceInterruptEfcPaletteTransition() noexcept;
    void initializeAudioPresentation();
    void initializeItemPresentation();
    void initializeTournamentPresentation();
    void initializeGraphPresentation();
    bool openMainCommandWindow(PmBasicAbiState& state);
    bool redrawMainCommandWindow(int selection);
    void closeMainCommandWindow() noexcept;
    std::string resolvePatternFilename(const std::string& value) const;
    bool loadPattern(PmBasicAbiState& state, bool append);
    bool loadGeneratedPattern(PmBasicAbiState& state, std::string resource,
                              bool append);
    void capturePatternRect(PmBasicAbiState& state);
    bool captureBackupRect(PmBasicAbiState& state, int bank,
                           int xBytes, int y, int widthBytes, int height,
                           int& record);
    void restorePatternRecords(PmBasicAbiState& state, int bank,
                               int firstRecord, int count);
    void captureTextWindowBackup(PmBasicAbiState& state, int type);
    void restoreTextWindowBackup(PmBasicAbiState& state, int type);
    bool loadGeneratedFace(PmBasicAbiState& state, std::string resource);
    void updateItemSelectorFocusGroups(const std::array<int,4>& selections, bool pointer);
    void captureWIDMULTBackups(PmBasicAbiState& state, int type,
                               int itemCount, int xBytes = -1, int y = -1);
    void drawWIDMULTPage(PmBasicAbiState& state, int type, int count, bool controls = true);
    void restoreWIDMULTBackups(PmBasicAbiState& state, int retainedSlot = -1, bool selectedOnly = false);
    void updateDiskCursor(PmBasicAbiState& state, int selection);
    void putLiveBackupSlot(PmBasicAbiState& state, int bank, int slot);
    bool captureWindowBankRect(PmBasicAbiState& state, int bank, int xBytes,
                               int y, int widthBytes, int height, int& slot);
    void rasterizeTextLine(PmBasicAbiState& state, int type,
                           std::string_view line, bool advanceLine = true);
    void drawTextWindowFrame(PmBasicAbiState& state, int type);
    void drawTextFaceFrame(PmBasicAbiState& state, int type, int standaloneFrame = 0);
    void clearPattern(PmBasicAbiState& state);
    void blitPattern(PmBasicAbiState& state, bool masked = false,
                     bool offsetDestination = false,
                     std::int32_t forcedMode = -1,
                     std::int32_t clipXBytes = -1,
                     std::int32_t clipY = -1,
                     std::int32_t clipWidthBytes = -1,
                     std::int32_t clipHeight = -1,
                     bool overlapEffect = false, bool maskOnly = false);
    void blitMaskedPattern(PmBasicAbiState& state, bool offsetDestination,
                           bool useCropRegisters = false);
    void setPatternError(PmBasicAbiState& state, std::int32_t code,
                         std::string detail = {});
    void setPatternOperationError(PmBasicAbiState& state, std::string detail);
    void setFaceError(PmBasicAbiState& state, std::int32_t code,
                      std::string detail);
    void clearFace(PmBasicAbiState& state);
    bool loadFace(PmBasicAbiState& state);
    bool composeResourceSurface(PmBasicAbiState& state,
                                std::string_view resource,
                                std::vector<std::uint8_t>& pixels,
                                std::vector<std::uint8_t>& alpha,
                                int width, int height,
                                std::size_t& changedPixels,
                                int destinationX = 0,
                                int destinationY = 0);
    bool composeFrame(PmBasicAbiState& state, std::int32_t frameNumber);
    bool ensureRpgCalendarBank(PmBasicAbiState& state);
    bool paintSourceCalendar(PmBasicAbiState& state, bool includeFrame);
    bool drawRpgFrameUnit(PmBasicAbiState& state,
                          std::int32_t destinationY = 107);
    bool paintSourceProfileFields(PmBasicAbiState& state,
                                  std::int32_t& paintedParts);
    bool composeRoomPicture(PmBasicAbiState& state, std::int32_t picture, bool overlap = false);
    bool ensureMushaDirectionBank(PmBasicAbiState& state);
    bool openMushaDirectionPanel(PmBasicAbiState& state);
    bool closeMushaDirectionPanel(PmBasicAbiState& state);
    bool paintMushaDirectionPanel(PmBasicAbiState& state,
                                 int selected = 0, bool fullRedraw = true);
    bool composeProfile(PmBasicAbiState& state, std::int32_t operation);
    bool loadEventSurface(PmBasicAbiState& state, std::string_view resource);
    bool captureAnimeSmallWindowBackup();
    void restoreAnimeWindowBackup();
    bool loadAnimePattern(PmBasicAbiState& state, std::int32_t bank,
                          std::string_view resource, bool append);
    bool blitAnimePattern(PmBasicAbiState& state, std::int32_t bank,
                          std::int32_t xBytes, std::int32_t y,
                          std::int32_t record, bool offsetByRecordOrigin = false);
    void resetAnimeWorkingFrame(std::int32_t bankNumber);
    void presentAnimeCrop();
    void copyAnimeWorkingRect(std::int32_t sourceXBytes, std::int32_t sourceY,
                              std::int32_t destinationXBytes,
                              std::int32_t destinationY,
                              std::int32_t widthBytes, std::int32_t height);
    bool composeGirl(PmBasicAbiState& state,
                     std::int32_t operation,
                     std::int32_t directAge = -1,
                     std::int32_t directBody = -1,
                     std::int32_t directFace = -1,
                     std::int32_t directBreast = -1,
                     std::int32_t directDress = -1,
                     std::int32_t directDamage = -1,
                     std::uint8_t pictureSelector = 0);
    void updateTextFacePosition(PmBasicAbiState& state, std::int32_t type,
                                std::int32_t x, std::int32_t y,
                                std::int32_t facePosition);
    PatternBank& selectedPatternBank();
    const PatternBank* findPatternBank(std::int32_t bank) const;
    void recordTextEvent(ScriptTextEventKind kind,
                         PmBasicAbiState& state,
                         int windowType,
                         std::string text = {});
    void loadProgram(const std::vector<std::string>& targets,
                     bool enforceTextCapacity = true);
    void processNameInChild(PmBasicAbiState& state);
    void writeVariable(PmBasicAbiState& state, const std::string& name,
                       std::int32_t value);
    std::int32_t readVariable(const PmBasicAbiState& state,
                              const std::string& name) const;
    void writeStringVariable(PmBasicAbiState& state, const std::string& name,
                             std::string value) const;
    std::string readStringVariable(const PmBasicAbiState& state,
                                   const std::string& name) const;
    std::int32_t nextRandomSample();
    std::int32_t sourceRandam(PmBasicAbiState& state, std::uint16_t maximum);
    std::uint16_t readRetailRandomSeed();
    void updateCalendar(PmBasicAbiState& state, std::int32_t operation);
    bool applyClassicSaveFields(const Pc98SaveData& save);
    std::filesystem::path classicSlotPath(std::int32_t slot) const;
    std::optional<std::filesystem::path> existingClassicSlotPath(
        std::int32_t slot) const;

    const ScriptProvider& provider_;
    std::shared_ptr<const Pc98GlyphAtlas> pc98GlyphAtlas_;
    std::shared_ptr<const Pc98VisualCatalog> pc98VisualCatalog_;
    MushaRuntime mushaRuntime_;
    WwMushaAdapter wwMushaAdapter_;
    // One-shot input mirror used only for original WIDDIRSL button pixels.
    // Movement remains owned by MushaRuntime / WwMushaAdapter.
    std::optional<MushaInputFrame> pendingMushaDirectionInput_;
    // Parent-owned guest DATA region returned by PARC(3,1). It survives
    // replacing the current child COM image.
    Pc98GuestBuffers guestBuffers_;
    NativeApi nativeApi_;
    Pc98ChildRuntime childRuntime_;
    PmBasicRuntime runtime_;
    PmScript program_{};
    std::string currentProgram_;
    std::optional<std::int32_t> menuSelection_;
    std::optional<Pc98NameInMouseInput> nameInMouseInput_;
    bool nameInSkipRequested_{};
    std::optional<std::int32_t> dialogSelection_;
    std::deque<std::int32_t> dialogSelections_;
    std::deque<std::int32_t> randomSamplesForTesting_;
    Pc98RetailRng retailRng_{};
    std::deque<std::uint16_t> retailTimerSeedsForTesting_;
    std::int32_t iconSearchNext_{};
    std::size_t scriptsLoaded_{};
    std::size_t totalSteps_{};
    std::size_t totalNativeCalls_{};
    std::vector<std::string> loadHistory_;
    RuntimeResult lastResult_{};
    std::deque<ScriptTextEvent> textEvents_;
    std::filesystem::path classicSaveDirectory_;
    std::vector<std::uint8_t> lastAsmBufferDump_;
    // The byte range known to occupy TEXTPSEG:[TEXTPSTARTOFS] after the
    // latest LOAD. Multi-file loads omit each non-final 1Ah marker because
    // BBTEXT appends the next text at TEXTPLEN, then retain the final file's
    // bytes and BBUNLOCK's zero-WORD tail. Untracked stale TEXTBUF bytes are
    // deliberately not fabricated for out-of-range XDBG reads.
    std::vector<std::uint8_t> latestScriptTextBufferBytes_;

    std::optional<Pc98SaveData> classicSaveTemplate_;
    std::map<std::int32_t, PatternBank> patternBanks_;
    Pc98VideoState video_;
    RetailBackgroundState virtualBackground_;
    RetailBackgroundState girlBedBackground_; // ARA003 raster cache
    RetailFaceState face_;
    RetailGirlState girl_;
    RetailEventState event_;
    RetailAnimeState anime_;
    RetailEffectState effect_;
    Pc98VideoEffects videoEffects_;
    Pc98TickScheduler tickScheduler_;
    Pc98HostInput hostInput_;
    bool developerShopsEnabled_{};
    bool developerShopsOwnsLatch_{}; // host override only, never the original unlock
    RetailAudioState audio_;
    std::vector<RetailAudioState> pendingAudioCommands_;
    std::optional<RetailAudioState> audioRestoreBaseline_;
    SourceAudioCapabilities sourceAudioCapabilities_{};
    RetailItemPresentationState item_;
    bool itemPageReleasePending_ = false; // physical host input fence; not guest state
    RetailTournamentState tournament_;
    MainCommandWindowBacking mainCommandWindowBacking_;
    // WIDGRAP BACK_SAVE frames. BACK_LOAD restores rectangles in reverse.
    std::vector<GraphBarBacking> graphFrameBackings_;
    std::array<std::array<std::uint8_t, 16>, 4> tournamentElementAttributes_{};
    RetailPaletteState palette_;
    int patternDrawTarget_{}; // SSGR: 0=ARAVRM, 1=ARA001, 3=ARA003
    std::int32_t selectedPatternBank_{};
    std::int32_t ptmdOverlapMode_{};
    std::string hostWaitResumeNative_;
    KeyAnyWaitPhase keyAnyWaitPhase_{KeyAnyWaitPhase::None};
    std::optional<std::uint64_t> hostTick60_;
    std::uint64_t hostLoadSerial_{};
    std::uint64_t mushaPresentationSerial_{};
    bool interactive_{true};
    bool openingPresentationSync_{};
    bool logicOnlyRasterSkipForTesting_{};
    // The retail BBLOOP handles BBCOMPLIN AX=1 by calling WAITU and loading
    // MAINLOOP. Keep this outer-loop continuation across a yielded host wait.
    std::optional<PmSourceLocation> pendingBbloopMainLoopRestart_;
    bool active_{};
    bool pc98KeyInputRequested_{};
    Pc98GraphicsCommandRecorder graphicsRecorder_;
};

} // namespace pm2
