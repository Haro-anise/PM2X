#include "pm2/version.hpp"
#include "pm2/pc98_disk_raster.hpp"
#include "pm2/audio.hpp"
#include "pm2/host_clock.hpp"
#include "pm2/host_runtime_gate.hpp"
#include "pm2/presentation.hpp"
#include "pm2/pm2_renderer.hpp"
#include "pm2/physical_input_release_guard.hpp"
#include "pm2/pc98_layout.hpp"
#include "pm2/pc98_asm_palette_effects.hpp"
#include "pm2/pc98_system_palette.hpp"
#include "pm2/pc98_text.hpp"
#include "pm2/pc98_mouse_cursor.hpp"
#include "pm2/startup_selector.hpp"
#include "pm2/sdl_pointer_coordinates.hpp"
#include "pm2/retail_session.hpp"
#include "pm2/retail_shell_bridge.hpp"
#include "pm2/resource_provider.hpp"
#include "pm2/sdl2_compat.hpp"
#ifdef PM2X_R36S_PORT
#include "pm2/r36s_port.hpp"
#endif
#include "pm2/sdl_audio.hpp"
#include "pm2/shell.hpp"
#include "pm2/ui_layout_registry.hpp"
#include "pm2/ui_geometry_trace.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

namespace {
using pm2::ShellAction;

bool physical_transition(const SDL_Event& ev, int& token, bool& down) {
    constexpr int kKeyboardTokenBase = 0x10000;
    constexpr int kControllerTokenBase = 0x20000;
    constexpr int kMouseTokenBase = 0x30000;
    if ((ev.type == SDL_MOUSEBUTTONDOWN || ev.type == SDL_MOUSEBUTTONUP) &&
        ev.button.which != SDL_TOUCH_MOUSEID) {
        token = kMouseTokenBase + ev.button.button;
        down = ev.type == SDL_MOUSEBUTTONDOWN;
        return true;
    }
    if (ev.type == SDL_KEYDOWN || ev.type == SDL_KEYUP) {
        if (ev.type == SDL_KEYDOWN && ev.key.repeat) return false;
        token = kKeyboardTokenBase + static_cast<int>(ev.key.keysym.scancode);
        down = ev.type == SDL_KEYDOWN;
        return true;
    }
    if (ev.type == SDL_CONTROLLERBUTTONDOWN || ev.type == SDL_CONTROLLERBUTTONUP) {
        token = kControllerTokenBase + static_cast<int>(ev.cbutton.button);
        down = ev.type == SDL_CONTROLLERBUTTONDOWN;
        return true;
    }
    return false;
}

bool pc98_host_key_from_sdl_symbol(SDL_Keycode symbol,
                                   pm2::Pc98HostKey& key) noexcept {
    switch (symbol) {
    case SDLK_LEFT: key = pm2::Pc98HostKey::ArrowLeft; return true;
    case SDLK_RIGHT: key = pm2::Pc98HostKey::ArrowRight; return true;
    case SDLK_UP: key = pm2::Pc98HostKey::ArrowUp; return true;
    case SDLK_DOWN: key = pm2::Pc98HostKey::ArrowDown; return true;
    case '0': key = pm2::Pc98HostKey::Digit0; return true;
    case '1': key = pm2::Pc98HostKey::Digit1; return true;
    case '2': key = pm2::Pc98HostKey::Digit2; return true;
    case '3': key = pm2::Pc98HostKey::Digit3; return true;
    case '4': key = pm2::Pc98HostKey::Digit4; return true;
    case '5': key = pm2::Pc98HostKey::Digit5; return true;
    case '6': key = pm2::Pc98HostKey::Digit6; return true;
    case '7': key = pm2::Pc98HostKey::Digit7; return true;
    case '8': key = pm2::Pc98HostKey::Digit8; return true;
    case '9': key = pm2::Pc98HostKey::Digit9; return true;
    case SDLK_KP_0: key = pm2::Pc98HostKey::Numpad0; return true;
    case SDLK_KP_1: key = pm2::Pc98HostKey::Numpad1; return true;
    case SDLK_KP_2: key = pm2::Pc98HostKey::Numpad2; return true;
    case SDLK_KP_3: key = pm2::Pc98HostKey::Numpad3; return true;
    case SDLK_KP_4: key = pm2::Pc98HostKey::Numpad4; return true;
    case SDLK_KP_5: key = pm2::Pc98HostKey::Numpad5; return true;
    case SDLK_KP_6: key = pm2::Pc98HostKey::Numpad6; return true;
    case SDLK_KP_7: key = pm2::Pc98HostKey::Numpad7; return true;
    case SDLK_KP_8: key = pm2::Pc98HostKey::Numpad8; return true;
    case SDLK_KP_9: key = pm2::Pc98HostKey::Numpad9; return true;
    case 'z': case 'Z': key = pm2::Pc98HostKey::Z; return true;
    case 'x': case 'X': key = pm2::Pc98HostKey::X; return true;
    case SDLK_SPACE: key = pm2::Pc98HostKey::Space; return true;
    case SDLK_RETURN: case SDLK_KP_ENTER:
        key = pm2::Pc98HostKey::Enter; return true;
    case SDLK_PAGEUP: key = pm2::Pc98HostKey::PageUp; return true;
    case SDLK_INSERT: key = pm2::Pc98HostKey::Insert; return true;
    case SDLK_ESCAPE: key = pm2::Pc98HostKey::Escape; return true;
    case SDLK_HOME: key = pm2::Pc98HostKey::Home; return true;
    case SDLK_HELP: case SDLK_END: key = pm2::Pc98HostKey::Help; return true;
    case 'o': case 'O': key = pm2::Pc98HostKey::O; return true;
    case 'm': case 'M': key = pm2::Pc98HostKey::M; return true;
    case 'y': case 'Y': key = pm2::Pc98HostKey::Y; return true;
    case SDLK_F3: key = pm2::Pc98HostKey::F3; return true;
    case SDLK_KP_DIVIDE: key = pm2::Pc98HostKey::NumpadDivide; return true;
    case SDLK_PLUS: case ';': key = pm2::Pc98HostKey::MainPlus; return true;
    case SDLK_KP_PLUS: key = pm2::Pc98HostKey::NumpadPlus; return true;
    case SDLK_TAB: key = pm2::Pc98HostKey::Tab; return true;
    case SDLK_PAGEDOWN: key = pm2::Pc98HostKey::PageDown; return true;
    case SDLK_DELETE: key = pm2::Pc98HostKey::Delete; return true;
    case SDLK_LSHIFT: key = pm2::Pc98HostKey::LeftShift; return true;
    case SDLK_RSHIFT: key = pm2::Pc98HostKey::RightShift; return true;
    case SDLK_PAUSE: key = pm2::Pc98HostKey::Stop; return true;
    default: return false;
    }
}

#ifdef PM2X_R36S_PORT
// HH2D's GO-Super layout. Indexed by SDL logical button.
constexpr std::array<int, 15> goSuperRawButton{
    1, 0, 2, 3, 12, 14, 13, 15, 16, 4, 5, 8, 9, 10, 11
};

bool host_key_action(pm2::Pc98HostKey key, ShellAction& action) {
    using Key = pm2::Pc98HostKey;
    switch (key) {
    case Key::ArrowUp: action = ShellAction::Up; return true;
    case Key::ArrowDown: action = ShellAction::Down; return true;
    case Key::ArrowLeft: action = ShellAction::Left; return true;
    case Key::ArrowRight: action = ShellAction::Right; return true;
    case Key::PageUp: action = ShellAction::PageUp; return true;
    case Key::PageDown: action = ShellAction::PageDown; return true;
    case Key::Enter: action = ShellAction::Confirm; return true;
    case Key::Escape: action = ShellAction::Back; return true;
    default: return false;
    }
}
#endif

bool event_action(const SDL_Event& ev, ShellAction& out) {
    if (ev.type == SDL_MOUSEBUTTONDOWN &&
        ev.button.which != SDL_TOUCH_MOUSEID && ev.button.button == SDL_BUTTON_RIGHT) {
        out = ShellAction::Back;
        return true;
    }
    if (ev.type == SDL_KEYDOWN && !ev.key.repeat) {
        switch (ev.key.keysym.sym) {
        case SDLK_UP: out=ShellAction::Up; return true;
        case SDLK_DOWN: out=ShellAction::Down; return true;
        case SDLK_LEFT: out=ShellAction::Left; return true;
        case SDLK_RIGHT: out=ShellAction::Right; return true;
        case SDLK_PAGEUP: out=ShellAction::PageUp; return true;
        case SDLK_PAGEDOWN: out=ShellAction::PageDown; return true;
        case SDLK_RETURN: out=ShellAction::Confirm; return true;
        case SDLK_ESCAPE: out=ShellAction::Back; return true;
        default: return false;
        }
    }
    if (ev.type == SDL_CONTROLLERBUTTONDOWN) {
        switch (ev.cbutton.button) {
        case SDL_CONTROLLER_BUTTON_DPAD_UP: out=ShellAction::Up; return true;
        case SDL_CONTROLLER_BUTTON_DPAD_DOWN: out=ShellAction::Down; return true;
        case SDL_CONTROLLER_BUTTON_DPAD_LEFT: out=ShellAction::Left; return true;
        case SDL_CONTROLLER_BUTTON_DPAD_RIGHT: out=ShellAction::Right; return true;
        case SDL_CONTROLLER_BUTTON_A: out=ShellAction::Confirm; return true;
        case SDL_CONTROLLER_BUTTON_B: out=ShellAction::Back; return true;
        default: return false;
        }
    }
    return false;
}

bool route_save_load_modal_action(pm2::ShellState& state,
                                  pm2::RetailSession& retail,
                                  ShellAction action,
                                  std::uint64_t hostTick) {
    if (retail.screenContext().owner() != pm2::HostScreenOwner::Modal ||
        retail.screenContext().modal != pm2::HostScreenModal::SaveLoad) {
        return false;
    }
    if (retail.view().pendingInput == pm2::PendingInputKind::Dialog) {
        if (action == ShellAction::Up || action == ShellAction::Left) {
            (void)pm2::move_retail_ui_focus(
                state, retail, pm2::Pm2FocusDirection::Up);
            return true;
        }
        if (action == ShellAction::Down || action == ShellAction::Right) {
            (void)pm2::move_retail_ui_focus(
                state, retail, pm2::Pm2FocusDirection::Down);
            return true;
        }
        if (action == ShellAction::Confirm) {
            (void)pm2::submit_retail_dialog(
                state, retail, state.ui_focus_semantic_id, hostTick);
            return true;
        }
        if (action == ShellAction::Back) {
            (void)retail.submitSelectionAt(-1, hostTick);
            pm2::sync_shell_to_retail(state, retail.view(), retail.screenContext());
            return true;
        }
        return true;
    }
    if (retail.view().pendingInput != pm2::PendingInputKind::SaveLoad) {
        return true;
    }
    if (action == ShellAction::Up || action == ShellAction::Left) {
        (void)pm2::move_retail_ui_focus(
            state, retail, pm2::Pm2FocusDirection::Up);
        return true;
    }
    if (action == ShellAction::Down || action == ShellAction::Right) {
        (void)pm2::move_retail_ui_focus(
            state, retail, pm2::Pm2FocusDirection::Down);
        return true;
    }
    if (action == ShellAction::Confirm) {
        if(state.ui_focus_semantic_id<1)return true;
        (void)pm2::submit_retail_dialog(
            state, retail, state.ui_focus_semantic_id, hostTick);
        return true;
    }
    if (action == ShellAction::Back) {
        const int cancelSelection = -1; // DTSLC_MAIN_CANCEL
        (void)retail.submitSelectionAt(cancelSelection, hostTick);
        pm2::sync_shell_to_retail(state, retail.view(), retail.screenContext());
        return true;
    }
    return true;
}

bool load_pc98_font_for_executable(const char* executable,
                                   const std::filesystem::path& retailDirectory,
                                   pm2::Pc98GlyphAtlas& glyphs,
                                   std::string& error) {
    if (const char* env = std::getenv("PM2X_PC98_FONT"); env != nullptr && *env != '\0') {
        if (std::filesystem::path(env).filename() != "FONT.BMP") {
            error = "PM2X_PC98_FONT must point to FONT.BMP";
            return false;
        }
        return pm2::loadPc98JpnFontBmpFile(env, glyphs, error);
    }
    std::error_code filesystemError;
    const auto executablePath = std::filesystem::absolute(executable, filesystemError);
    auto directory = filesystemError ? std::filesystem::path(executable).parent_path()
                                     : executablePath.parent_path();
    if (directory.empty()) directory = std::filesystem::current_path();
    const auto tryDirectory = [&](const std::filesystem::path& path) {
        const auto candidate = path / "FONT.BMP";
        std::error_code statError;
        if (!std::filesystem::is_regular_file(candidate, statError)) return false;
        if (!pm2::loadPc98JpnFontBmpFile(candidate.string(), glyphs, error)) return false;
        std::cerr << "PC-98 font: " << candidate << '\n';
        return true;
    };
    if (tryDirectory(retailDirectory) ||
        tryDirectory(retailDirectory / "resources" / "pc98")) return true;
    if (tryDirectory(directory / "resources" / "pc98") ||
        tryDirectory(directory)) return true;
    if (error.empty()) error = "FONT.BMP not found in PC-98 retail directory or shared resources";
    return false;
}

bool render_frame(const pm2::ShellState& state,
                  const pm2::HostScreenContext* context,
                  const pm2::PM2GameStateView* retailView,
                  pm2::Image& frame, std::string& error,
                  const pm2::Pc98GlyphAtlas* glyphs,
                  const pm2::Pc98VisualCatalog* visuals,
                  pm2::HostFrameCache* hostFrameCache,
                  pm2::PresentationInputViewport* inputViewport,
                  const pm2::NewGameSetupState* setupOverride = nullptr,
                  const pm2::Pc98PaletteTable* setupPalette = nullptr) {
    if (inputViewport) *inputViewport = {};
    const auto scene = context ? pm2::scene_for_host_context(state, *context)
                               : state.scene;
    const pm2::PM2Renderer renderer(pm2::Pc98HostLayout::retail640x480(),
                                    glyphs, visuals);

    if (context && context->owner() == pm2::HostScreenOwner::Modal) {
        if (context->modal != pm2::HostScreenModal::SaveLoad ||
            retailView == nullptr || hostFrameCache == nullptr) {
            error = "Save/Load modal has no retail view or frozen-frame cache";
            return false;
        }
        if (retailView->disk.open && retailView->background.active) {
            if (inputViewport) *inputViewport = {0,40,640,400};
            return pm2::renderLiveDiskPage(*retailView,state.ui_focus_semantic_id,frame,error);
        }
        const auto* frozen = hostFrameCache->frozenBase(*context);
        if (frozen == nullptr && context->baseOwner == pm2::HostScreenOwner::Battle) {
            auto battleBase = *context;
            battleBase.closeModal();
            if (!renderer.render(battleBase, pm2::SceneId::MushaBattle,
                                 retailView, frame, error,
                                 hostFrameCache->battleBackdrop(battleBase))) {
                return false;
            }
            hostFrameCache->capture(battleBase, pm2::SceneId::MushaBattle, frame);
            frozen = hostFrameCache->frozenBase(*context);
        }
        if (frozen == nullptr) {
            error = "Save/Load modal requires a previously captured frozen base frame";
            return false;
        }
        if (inputViewport) *inputViewport = {0, 40, 640, 400};
        return pm2::compose_save_load_modal(*frozen, *retailView,
                                            state.ui_focus_semantic_id, glyphs,
                                            frame, error, visuals);
    }

    if (context && context->ownsRetail()) {
        if (retailView == nullptr) {
            error = "Retail screen owner has no PM2GameStateView";
            return false;
        }
        auto presentationView = *retailView;
        if (setupOverride) presentationView.newGameSetup = *setupOverride;
        const bool sourceItemControlFocused =
            presentationView.pendingInput == pm2::PendingInputKind::Dialog &&
            presentationView.pendingOptionCount > 0 &&
            (presentationView.pendingNative == "ITEMSLCT" ||
             presentationView.pendingNative == "ITEMST") &&
            presentationView.pendingItemSelectorType >= 1 &&
            presentationView.pendingItemSelectorType <= 4 &&
            state.ui_focus_semantic_id >= pm2::Pc98WIDMULTShopLayout::pageDownSemanticId &&
            state.ui_focus_semantic_id <= pm2::Pc98WIDMULTShopLayout::removeArmorSemanticId;
        if (presentationView.pendingInput == pm2::PendingInputKind::Dialog &&
            presentationView.pendingOptionCount > 0) {
            presentationView.pendingSelection = sourceItemControlFocused ||
                state.ui_focus_semantic_id == pm2::kNoUiFocusSemanticId ? -1
                : std::clamp(state.ui_focus_semantic_id, 0,
                             presentationView.pendingOptionCount - 1);
        }
        if (context->baseOwner == pm2::HostScreenOwner::Battle &&
            state.ui_focus_semantic_id == pm2::kNoUiFocusSemanticId) {
            presentationView.pendingSelection = pm2::kNoUiFocusSemanticId;
        }
        const auto layoutDetails =
            pm2::build_ui_layout_details(presentationView, *context);
        const bool hasBattleSourceTargets =
            context->baseOwner == pm2::HostScreenOwner::Battle &&
            !layoutDetails.focus_targets.empty();
        const int hostSelectedSemanticId =
            presentationView.pendingInput == pm2::PendingInputKind::NewGameSetup ||
            sourceItemControlFocused || hasBattleSourceTargets
                ? state.ui_focus_semantic_id
                : pm2::kNoUiFocusSemanticId;
        const auto uiSnapshot = pm2::resolve_ui_layout_snapshot(
            presentationView, *context, layoutDetails,
            setupPalette ? pm2::kNoUiFocusSemanticId : hostSelectedSemanticId);
        static std::uint64_t renderFrameId = 0;
        const auto frameId = ++renderFrameId;
        const bool rendered = renderer.render(
            *context, scene, &presentationView, frame, error,
            hostFrameCache ? hostFrameCache->battleBackdrop(*context) : nullptr,
            &uiSnapshot, inputViewport, setupPalette);
        if (rendered && hostFrameCache != nullptr) {
            hostFrameCache->capture(*context, scene, frame);
            if (context->owner() == pm2::HostScreenOwner::MushaField &&
                scene == pm2::SceneId::MushaField) {
                hostFrameCache->captureBattleBackdrop(*context, frame);
            }
        }
        if (rendered) {
            const char* tracePath = std::getenv("PM2X_GEOMETRY_TRACE_PATH");
            if (tracePath != nullptr && *tracePath != '\0') {
                std::ofstream stream(tracePath, std::ios::app);
                if (stream) pm2::writeUiGeometryTrace(
                    stream, uiSnapshot, presentationView.currentProgram, frameId);
            }
        }
        return rendered;
    }

    pm2::HostScreenContext shellContext;
    shellContext.returnToShell();
    return renderer.render(shellContext, scene, nullptr, frame, error,
                           nullptr, nullptr, inputViewport);
}

bool route_retail_action(pm2::ShellState& state, pm2::RetailSession& retail,
                         ShellAction action, std::uint64_t hostTick) {
    if (retail.screenContext().owner() == pm2::HostScreenOwner::Battle) return true;
    if (!retail.screenContext().ownsRetail()) return false;
    if (retail.view().pendingInput == pm2::PendingInputKind::MushaField) {
        return pm2::submit_retail_musha_action(state, retail, action, hostTick);
    }
    return false;
}

int self_test() {
    pm2::Image frame;
    frame.width = 640;
    frame.height = 480;
    frame.pixels.assign(640U * 480U * 4U, 0U);
    if (!frame.valid() || frame.width != 640U || frame.height != 480U) return 3;
    std::cout << "PM2X shell self-test: PASS\n";
    return 0;
}

int retail_self_test(const std::filesystem::path& pc98_root,
                     const pm2::Pc98GlyphAtlas* glyphs, bool deep = false) {
    std::string error; pm2::Image frame;
    pm2::ShellState state;
    state.scene = pm2::SceneId::RetailBoot;
    pm2::RetailSession retail(pc98_root);
    retail.session().setPc98GlyphAtlas(glyphs);
    if (!pm2::start_retail_from_title(state, retail, 0)) {
        const auto& failure = retail.session().lastResult();
        std::cerr << "PC-98 retail START failed: " << failure.detail;
        if (failure.stoppedAt)
            std::cerr << " at " << failure.stoppedAt->script << ':'
                      << failure.stoppedAt->line;
        std::cerr << '\n';
        return 4;
    }
    // The source title has a hardware/audio selector before PARAINIT; a
    // current production NEW path then runs the interactive NAMEIN handler.
    // The headless self-test must drive both, rather than assuming a direct
    // PARAINIT -> OPENING shortcut that no longer exists.
    std::uint64_t hostTick = 0;
    const auto startupFailure = [&](const char* where) {
        const auto& v = retail.view();
        std::cerr << "Retail self-test startup: " << where << " program=" << v.currentProgram
                  << " native=" << v.pendingNative << " wait=" << static_cast<int>(v.pendingHostWait)
                  << " input=" << static_cast<int>(v.pendingInput) << " options=" << v.pendingOptionCount
                  << " detail=" << retail.progress().detail << '\n';
        return 5;
    };
    // Stock PC-98 without a MIDI board starts with its color/LCD chooser.
    // MIDI-capable configurations may have one or two earlier source prompts.
    for (int guard = 0; guard < 256 &&
         !pm2::sourceTitleSelectorPending(retail.view()); ++guard) {
        if (retail.view().pendingHostWait != pm2::PendingHostWaitKind::None) {
            hostTick += std::max<std::uint64_t>(1, retail.view().pendingWaitTicks);
            if (!retail.advanceAt(hostTick)) return startupFailure("advance wait");
        } else if (retail.view().pendingNative == "SLCTX" &&
                   retail.view().currentProgram == "START.TXT") {
            if (!retail.submitSelectionAt(0, ++hostTick)) return startupFailure("startup choice");
        } else if (retail.progress().kind == pm2::RetailProgressKind::BudgetContinuation) {
            if (!retail.advanceAt(++hostTick)) return startupFailure("advance budget");
        } else return startupFailure("unhandled initial boundary");
    }
    if (!pm2::sourceTitleSelectorPending(retail.view()) ||
        !retail.submitSelectionAt(0, ++hostTick)) return startupFailure("title choice");
    // Source child entry can be preceded by a timer/key poll. Do not require
    // the new-game selector to appear in the same host tick as the title click.
    for (int guard = 0; guard < 1024 &&
         retail.view().pendingInput != pm2::PendingInputKind::NewGameSetup; ++guard) {
        const auto progress = retail.progress();
        if (progress.kind == pm2::RetailProgressKind::UserAcknowledgement)
            (void)retail.acknowledgeUserWait(retail.screenContext().generation);
        else if (retail.view().pendingHostWait == pm2::PendingHostWaitKind::None &&
                 progress.kind != pm2::RetailProgressKind::BudgetContinuation)
            return startupFailure("unexpected NAMEIN boundary");
        hostTick = std::max(hostTick + 1U, retail.hostWait().startTick +
            std::max<std::uint64_t>(1U, retail.hostWait().requiredTicks));
        if (!retail.advanceAt(hostTick)) return startupFailure("NAMEIN advance");
        pm2::sync_shell_to_retail(state, retail.view(), retail.screenContext());
    }
    if (retail.view().pendingInput != pm2::PendingInputKind::NewGameSetup)
        return startupFailure("NAMEIN not reached");
    const auto entryClick = [&](int id) {
        const auto details = pm2::build_ui_layout_details(
            retail.view(), retail.screenContext());
        const auto layout = pm2::resolve_ui_layout_snapshot(
            retail.view(), retail.screenContext(), details,
            state.ui_focus_semantic_id);
        const auto* target = pm2::find_focus_target(layout.focus_targets, id);
        if (target == nullptr || !target->enabled) return false;
        return pm2::route_retail_ui_pointer_at(
            state, retail, target->bounds.center_x(),
            target->bounds.center_y(), ++hostTick);
    };
    // Exercise the production NAMEIN input semantics, using normal source
    // targets for names, birthdays, guardian age, and blood type.
    const auto entryIds = std::vector<int>{0, 60, 0, 60, 0, 3, 2, 10, 1, 0};
    for (const int id : entryIds) {
        if (!entryClick(id)) {
            std::cerr << "Retail self-test: entry target failed: " << id << '\n';
            return 5;
        }
    }
    pm2::sync_shell_to_retail(state, retail.view(), retail.screenContext());
    // The child module's close/fade sequence is also asynchronous.
    for (int guard = 0; guard < 1024 &&
         retail.view().currentProgram == "PARAINIT.TXT"; ++guard) {
        const auto progress = retail.progress();
        if (progress.kind == pm2::RetailProgressKind::UserAcknowledgement)
            (void)retail.acknowledgeUserWait(retail.screenContext().generation);
        else if (retail.view().pendingHostWait == pm2::PendingHostWaitKind::None &&
                 progress.kind != pm2::RetailProgressKind::BudgetContinuation)
            return startupFailure("unexpected opening boundary");
        hostTick = std::max(hostTick + 1U, retail.hostWait().startTick +
            std::max<std::uint64_t>(1U, retail.hostWait().requiredTicks));
        if (!retail.advanceAt(hostTick)) return startupFailure("opening advance");
        pm2::sync_shell_to_retail(state, retail.view(), retail.screenContext());
    }
    auto v=retail.view();
    if (v.currentProgram != "OPENING.TXT") return startupFailure("opening not reached");
    // Follow the REAL script handoff: OPENING may yield to MAINEVNT and
    // typewriter/timer work before MAINLOOP. Do not mistake an intermediate
    // source script for a native runtime failure.
    for (int guard = 0; guard < 6000 && retail.view().currentProgram != "MAINLOOP.TXT";
         ++guard) {
        const auto progress = retail.progress();
        if (progress.kind == pm2::RetailProgressKind::Fault ||
            progress.kind == pm2::RetailProgressKind::Finished ||
            progress.kind == pm2::RetailProgressKind::UnclassifiedYield) {
            std::cerr << "retail graph halted at " << retail.view().currentProgram
                      << " native=" << progress.nativeName
                      << " reason=" << progress.detail << "\n";
            return 6;
        }
        if (retail.view().pendingHostWait == pm2::PendingHostWaitKind::UserAck) {
            if (!retail.acknowledgeUserWait(retail.screenContext().generation)) {
                std::cerr << "retail ack rejected at " << retail.view().currentProgram << "\n";
                return 6;
            }
        } else if (retail.view().currentProgram == "OPENING.TXT" &&
                   retail.view().pendingHostWait == pm2::PendingHostWaitKind::Timer1) {
            (void)retail.requestOpeningSkip();
        }
        if (progress.kind == pm2::RetailProgressKind::Choice ||
            progress.kind == pm2::RetailProgressKind::KeyboardWait) {
            std::cerr << "retail unexpected input before main at "
                      << retail.view().currentProgram
                      << " native=" << progress.nativeName << "\n";
            return 6;
        }
        hostTick = std::max(hostTick + 1U, retail.hostWait().startTick +
            std::max<std::uint64_t>(1U, retail.hostWait().requiredTicks));
        if (!retail.advanceAt(hostTick)) {
            std::cerr << "retail advance failed at " << retail.view().currentProgram
                      << " native=" << retail.progress().nativeName
                      << " reason=" << retail.progress().detail << "\n";
            return 6;
        }
        pm2::sync_shell_to_retail(state, retail.view(), retail.screenContext());
        if (guard % 250 == 249) std::cerr << "retail graph step " << guard+1
                 << " at " << retail.view().currentProgram
                 << " native=" << retail.progress().nativeName << "\n";
    }
    v=retail.view();
    if (state.scene != pm2::SceneId::MainRoom ||
        v.currentProgram != "MAINLOOP.TXT" ||
        v.pendingInput != pm2::PendingInputKind::MainMenu ||
        v.year != 1210 || v.month < 1 || v.month > 12 ||
        v.day < 1 || v.day > 31 || v.age != 10 || v.gold != 500) {
        std::cerr << "Retail self-test main handoff: scene="
                  << static_cast<int>(state.scene) << " program=" << v.currentProgram
                  << " input=" << static_cast<int>(v.pendingInput)
                  << " date=" << v.year << '-' << v.month << '-' << v.day
                  << " age=" << v.age << " gold=" << v.gold
                  << " last=" << retail.progress().detail << "\n";
        return 7;
    }
    if (!render_frame(state, &retail.screenContext(), &retail.view(), frame,
                      error, glyphs, &retail.visualCatalog(), nullptr, nullptr))
        return 8;
    // Last-PT1 metadata is not the source page identity: MAINLOOP writes
    // portrait/HUD resources after composing the room backing in VRAM.
    if (!v.background.active || v.background.width != 640 ||
        v.background.height < 400 || v.background.indexedPixels.empty() ||
        (v.background.sourceScript != "MAINEVNT.TXT" &&
         v.background.sourceScript != "MAINLOOP.TXT")) {
        std::cerr << "main graphics: active=" << v.background.active
                  << " size=" << v.background.width << "x" << v.background.height
                  << " pixels=" << v.background.indexedPixels.size()
                  << " source=" << v.background.sourceScript
                  << " current=" << v.currentProgram << "\n";
        return 9;
    }
    const auto& displayVideo = retail.session().videoState();
    const auto& displayPage = displayVideo.page(displayVideo.displayPage());
    if (!displayPage.active ||
        displayPage.indexedPixels.size() != 640U * 400U ||
        v.background.indexedPixels != displayPage.indexedPixels) {
        std::cerr << "main page mismatch: active=" << displayPage.active
                  << " count=" << displayPage.indexedPixels.size()
                  << " background=" << v.background.indexedPixels.size()
                  << " page=" << static_cast<int>(displayVideo.displayPage()) << "\n";
        return 9;
    }
    state.ui_focus_semantic_id=0;
    if (!pm2::submit_retail_main_command(state,retail)) return 10;
    // A main command may print a paced source caption before its selector
    // becomes active. Drive legitimate guest timer waits, not an immediate
    // assumption that a keyboard result appears in the same host frame.
    for (int guard = 0; guard < 3000 &&
         state.scene != pm2::SceneId::RetailDialog; ++guard) {
        const auto progress = retail.progress();
        if (progress.kind == pm2::RetailProgressKind::Fault ||
            progress.kind == pm2::RetailProgressKind::UnclassifiedYield ||
            progress.kind == pm2::RetailProgressKind::Finished) break;
        if (progress.kind == pm2::RetailProgressKind::UserAcknowledgement)
            (void)retail.acknowledgeUserWait(retail.screenContext().generation);
        hostTick = std::max(hostTick + 1U, retail.hostWait().startTick +
            std::max<std::uint64_t>(1U, retail.hostWait().requiredTicks));
        if (!retail.advanceAt(hostTick)) break;
        pm2::sync_shell_to_retail(state, retail.view(), retail.screenContext());
    }
    if (state.scene != pm2::SceneId::RetailDialog ||
        retail.view().pendingInput != pm2::PendingInputKind::Dialog ||
        retail.view().pendingOptionCount <= 0) {
        std::cerr << "main command did not reach selection: scene="
                  << static_cast<int>(state.scene)
                  << " source=" << retail.view().currentProgram
                  << " native=" << retail.view().pendingNative
                  << " count=" << retail.view().pendingOptionCount
                  << " progress=" << retail.progress().detail << "\n";
        return 11;
    }
    if (!render_frame(state, &retail.screenContext(), &retail.view(), frame,
                      error, glyphs, &retail.visualCatalog(), nullptr, nullptr))
        return 12;
    std::cout << "PM2X retail self-test: PASS START->MAINLOOP "
              << v.year << '-' << v.month << '-' << v.day
              << " age=" << v.age << " gold=" << v.gold
              << "\n";
    if (!deep) return 0;
    // Follow one real, user-selectable source command through its own
    // confirmation handler.  Do not inject a synthetic game state or skip
    // the PM-BASIC interpreter's time/input boundaries.
    const auto firstDialog = retail.view().pendingNative;
    if (!retail.submitSelectionAt(0, ++hostTick)) {
        std::cerr << "first main dialog selection was rejected\n";
        return 14;
    }
    bool nextBoundary = false;
    for (int guard = 0; guard < 5000; ++guard) {
        const auto progress = retail.progress();
        if (progress.kind == pm2::RetailProgressKind::Fault ||
            progress.kind == pm2::RetailProgressKind::UnclassifiedYield ||
            progress.kind == pm2::RetailProgressKind::Finished) {
            std::cerr << "deep smoke stopped: " << retail.view().currentProgram
                      << " " << progress.detail << "\n";
            return 14;
        }
        if (progress.kind == pm2::RetailProgressKind::Choice ||
            progress.kind == pm2::RetailProgressKind::MushaFieldInput ||
            progress.kind == pm2::RetailProgressKind::KeyboardWait) {
            nextBoundary = true;
            break;
        }
        if (progress.kind == pm2::RetailProgressKind::UserAcknowledgement)
            (void)retail.acknowledgeUserWait(retail.screenContext().generation);
        hostTick = std::max(hostTick + 1U, retail.hostWait().startTick +
            std::max<std::uint64_t>(1U, retail.hostWait().requiredTicks));
        if (!retail.advanceAt(hostTick)) {
            std::cerr << "deep smoke advance failed: "
                      << retail.progress().detail << "\n";
            return 14;
        }
    }
    if (!nextBoundary) {
        std::cerr << "deep smoke ran out of script continuation budget\n";
        return 14;
    }
    std::cout << "PM2X deep retail: PASS " << firstDialog
              << " -> " << retail.view().currentProgram
              << " pending=" << retail.view().pendingNative
              << " choices=" << retail.view().pendingOptionCount << "\n";
    {
        if (!retail.submitSelectionAt(0, ++hostTick)) {
            std::cerr << "deep third action rejected\n";
            return 16;
        }
        for (int guard=0;guard<6000;++guard) {
            const auto progress=retail.progress();
            if (progress.kind==pm2::RetailProgressKind::Fault ||
                progress.kind==pm2::RetailProgressKind::UnclassifiedYield ||
                progress.kind==pm2::RetailProgressKind::Finished) {
                std::cerr << "deep third action fault at "
                          << retail.view().currentProgram << ": "
                          << progress.detail << "\n";
                return 16;
            }
            if (progress.kind==pm2::RetailProgressKind::Choice ||
                progress.kind==pm2::RetailProgressKind::MushaFieldInput ||
                progress.kind==pm2::RetailProgressKind::KeyboardWait) {
                std::cout << "PM2X third action: PASS "
                          << retail.view().currentProgram << " pending="
                          << retail.view().pendingNative << " choices="
                          << retail.view().pendingOptionCount << "\n";
                return 0;
            }
            if (progress.kind==pm2::RetailProgressKind::UserAcknowledgement)
                (void)retail.acknowledgeUserWait(retail.screenContext().generation);
            hostTick=std::max(hostTick+1U,retail.hostWait().startTick+
                std::max<std::uint64_t>(1U,retail.hostWait().requiredTicks));
            if (!retail.advanceAt(hostTick)) {
                std::cerr << "deep third action advance failed "
                          << retail.progress().detail << "\n";
                return 16;
            }
        }
        std::cerr << "deep third action exceeded 6000 continuations\n";
        return 16;
    }
    return 0;
}

int draw_sdl_frame(SDL_Renderer* renderer, SDL_Texture* texture,
                   bool stretch43 = false) {
    // Clear the whole backbuffer, including the bars outside the logical viewport.
    if (SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255) != 0 ||
        SDL_RenderClear(renderer) != 0) return -1;
    if (stretch43) {
        const SDL_Rect source{0, 40, 640, 400};
        const SDL_Rect target{0, 0, 640, 480};
        return SDL_RenderCopy(renderer, texture, &source, &target);
    }
    return SDL_RenderCopy(renderer, texture, nullptr, nullptr);
}

int sdl_self_test() {
    pm2::Image frame;
    frame.width = 640;
    frame.height = 480;
    frame.pixels.assign(640U * 480U * 4U, 0U);
    if (SDL_Init(SDL_INIT_VIDEO)!=0) { std::cerr<<SDL_GetError()<<"\n"; return 3; }
    SDL_Window* window=SDL_CreateWindow("PM2X SDL smoke",SDL_WINDOWPOS_CENTERED,SDL_WINDOWPOS_CENTERED,640,480,SDL_WINDOW_SHOWN);
    if (!window) { std::cerr<<SDL_GetError()<<"\n"; SDL_Quit(); return 3; }
    SDL_Renderer* renderer=SDL_CreateRenderer(window,-1,SDL_RENDERER_SOFTWARE);
    if (!renderer) { std::cerr<<SDL_GetError()<<"\n"; SDL_DestroyWindow(window); SDL_Quit(); return 3; }
    SDL_Texture* texture=SDL_CreateTexture(renderer,SDL_PIXELFORMAT_RGBA32,SDL_TEXTUREACCESS_STREAMING,640,480);
    int rc=0;
    if (!texture || !frame.valid()) rc=4;
    if (!rc && SDL_UpdateTexture(texture,nullptr,frame.pixels.data(),int(frame.width*4))!=0) rc=5;
    if (!rc) {
        SDL_RenderSetLogicalSize(renderer,640,480);
        if (draw_sdl_frame(renderer, texture) != 0) rc = 6;
        SDL_RenderPresent(renderer);
    }
    if (texture) SDL_DestroyTexture(texture);
    SDL_DestroyRenderer(renderer); SDL_DestroyWindow(window); SDL_Quit();
    if (rc) { std::cerr << "SDL smoke failed\n"; return rc; }
    std::cout << "PM2X SDL smoke: PASS\n";
    return 0;
}

} // namespace

int main(int argc, char** argv) {
    if (argc == 2 && std::string(argv[1]) == "--self-test") return self_test();
    if (argc == 2 && std::string(argv[1]) == "--sdl-self-test") return sdl_self_test();
    if (argc == 3 && (std::string(argv[1]) == "--retail-self-test" ||
                      std::string(argv[1]) == "--retail-deep-self-test")) {
        pm2::Pc98GlyphAtlas glyphs;
        std::string fontError;
        const bool loaded = load_pc98_font_for_executable(argv[0], argv[2], glyphs,
                                                          fontError);
        if (!loaded) std::cerr << "renderer diagnostic fallback: "
                               << fontError << "\n";
        return retail_self_test(argv[2], loaded ? &glyphs : nullptr,
                                std::string(argv[1]) == "--retail-deep-self-test");
    }
#ifdef __ANDROID__
    if (argc < 4) {
        std::cerr << "Android launch requires retail directory, GM SoundFont, and mute state\n";
        return 2;
    }
    const std::filesystem::path pc98_root = argv[1];
    if (SDL_setenv("PM2X_GM_SF2", argv[2], 1) != 0) {
        std::cerr << "could not set PM2X_GM_SF2\n";
        return 2;
    }
    std::error_code cwdError;
    std::filesystem::current_path(pc98_root, cwdError);
    if (cwdError) {
        std::cerr << "could not set the Android game-data directory: " << cwdError.message() << '\n';
        return 2;
    }
    const bool startMuted = std::string(argv[3]) == "1";
    const bool developerShops = false;
#else
    const auto usage = [] {
        std::cerr << "usage: pm2x [--debug] [<PC98-retail-directory>|--jp]\n"
                     "       default: game beside executable\n"
                     "       --debug: reveal developer shops automatically (no HELP/chord)\n"
                     "       pm2x --self-test\n"
                     "       pm2x --sdl-self-test\n"
                     "       pm2x --retail-self-test <PC98-retail-directory>\n"
                     "       pm2x --retail-deep-self-test <PC98-retail-directory>\n";
    };
    bool developerShops = false;
    std::string_view launchArg;
    for (int i = 1; i < argc; ++i) {
        const std::string_view arg = argv[i];
        if (arg == "--help") { usage(); return 0; }
        if (arg == "--debug") { developerShops = true; continue; }
        if (!launchArg.empty() || (arg.starts_with('-') && arg != "--jp")) {
            usage(); return 2;
        }
        launchArg = arg;
    }
    if (launchArg.empty()) launchArg = "--jp";
    std::error_code executableError;
    auto executablePath = std::filesystem::read_symlink("/proc/self/exe", executableError);
    if (executableError) executablePath = std::filesystem::absolute(argv[0]);
    const auto executableDirectory = executablePath.parent_path();
    const std::filesystem::path pc98_root =
        launchArg == "--jp" ? executableDirectory / "game" :
        std::filesystem::absolute(std::filesystem::path(launchArg));
    if (!std::filesystem::is_directory(pc98_root)) {
        std::cerr << "Game directory not found: " << pc98_root << '\n';
        return 2;
    }
    const bool startMuted = false;
#endif
    if (pm2::VersionDetector::detect(pc98_root).edition != pm2::GameEdition::Pc98JapaneseOriginal) {
        std::cerr << "Only the original Japanese PC-9801 retail data is supported.\n";
        return 2;
    }
#ifdef PM2X_R36S_PORT
    pm2::R36SPortSettings portSettings;
    std::string portSettingsError;
    const char* portRootEnv = std::getenv("PM2X_PORT_ROOT");
    const auto portRoot = portRootEnv != nullptr && *portRootEnv != '\0'
        ? std::filesystem::path(portRootEnv) : pc98_root.parent_path();
    const auto portConfigPath = portRoot / "config" / "pm2x.cfg";
    if (!portSettings.loadOrCreate(portConfigPath, portSettingsError)) {
        std::cerr << "R36S settings: " << portSettingsError << '\n';
        return 2;
    }
    const char* saveDirectoryEnv = std::getenv("PM2X_SAVE_DIR");
    const auto portSaveDirectory = saveDirectoryEnv != nullptr && *saveDirectoryEnv != '\0'
        ? std::filesystem::path(saveDirectoryEnv) : portRoot / "saves";
#endif
    std::string error;
    pm2::Pc98GlyphAtlas pc98Glyphs;
    std::string fontError;
    const bool hasPc98Glyphs = load_pc98_font_for_executable(
        argv[0], pc98_root, pc98Glyphs, fontError);
    if (!hasPc98Glyphs) {
        std::cerr << "PC-98 font unavailable: " << fontError << "\n";
        return 2;
    }
    const auto* glyphs = hasPc98Glyphs ? &pc98Glyphs : nullptr;
    std::cerr << "PM2X PC-98 native: source VRAM is the only display owner\n";
    std::unique_ptr<pm2::RetailSession> retail;
#ifdef PM2X_R36S_PORT
    if (SDL_Init(SDL_INIT_VIDEO) != 0) {
        std::cerr << "SDL video init failed: " << SDL_GetError() << '\n';
        return 3;
    }
    // The fullscreen handheld uses only the PC-98 software cursor.
    // Hide the host pointer before creating a window or rendering any frame.
    SDL_ShowCursor(0);
    SDL_SetHint("SDL_JOYSTICK_ALLOW_BACKGROUND_EVENTS", "1");
    if (!portSettings.controllerMapping.empty()) {
        const int mappingResult = SDL_GameControllerAddMapping(
            portSettings.controllerMapping.c_str());
        if (mappingResult < 0) {
            std::cerr << "R36S controller mapping rejected: "
                      << SDL_GetError() << '\n';
        } else {
            std::cerr << "R36S GO-Super controller mapping registered\n";
        }
    }
    if (SDL_InitSubSystem(SDL_INIT_GAMECONTROLLER | SDL_INIT_JOYSTICK) != 0) {
        std::cerr << "SDL GameController init failed: " << SDL_GetError() << '\n';
    } else {
        (void)SDL_GameControllerEventState(SDL_ENABLE);
        (void)SDL_JoystickEventState(SDL_ENABLE);
    }
#else
    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMECONTROLLER) != 0) {
        std::cerr << SDL_GetError() << '\n';
        return 3;
    }
#endif
#ifdef PM2X_R36S_PORT
    SDL_Window* window=SDL_CreateWindow("PM2X R36S",SDL_WINDOWPOS_CENTERED,
        SDL_WINDOWPOS_CENTERED,640,480,SDL_WINDOW_SHOWN|SDL_WINDOW_FULLSCREEN_DESKTOP);
#else
    SDL_Window* window=SDL_CreateWindow("PM2X PC-98 Native",SDL_WINDOWPOS_CENTERED,SDL_WINDOWPOS_CENTERED,960,720,SDL_WINDOW_SHOWN|SDL_WINDOW_RESIZABLE);
#endif
    if (!window) { std::cerr<<SDL_GetError()<<"\n"; SDL_Quit(); return 3; }
#ifdef PM2X_R36S_PORT
    SDL_ShowCursor(0);
#endif
    SDL_Renderer* renderer=SDL_CreateRenderer(window,-1,SDL_RENDERER_ACCELERATED|SDL_RENDERER_PRESENTVSYNC);
#ifdef PM2X_R36S_PORT
    const bool rendererHasVsync = renderer != nullptr;
#endif
    if (!renderer) renderer=SDL_CreateRenderer(window,-1,SDL_RENDERER_SOFTWARE);
    if (!renderer) { std::cerr<<SDL_GetError()<<"\n"; SDL_DestroyWindow(window); SDL_Quit(); return 3; }
    SDL_RenderSetLogicalSize(renderer,640,480);
    SDL_Texture* texture=SDL_CreateTexture(renderer,SDL_PIXELFORMAT_RGBA32,SDL_TEXTUREACCESS_STREAMING,640,480);
    if (!texture) { std::cerr<<SDL_GetError()<<"\n"; SDL_DestroyRenderer(renderer); SDL_DestroyWindow(window); SDL_Quit(); return 3; }

    SDL_GameController* pad=nullptr;
#ifdef PM2X_R36S_PORT
    SDL_Joystick* joystick = nullptr;
    bool rawGoSuper = false;
    const char* rawOverride = std::getenv("PM2X_RAW_PAD");
    const bool defaultMapping = portSettings.usesDefaultControllerMapping();
    const auto connectPad = [&]() {
        const int count = SDL_NumJoysticks();
        std::cerr << "R36S SDL joystick devices: " << count << '\n';
        for (int i = 0; i < count; ++i) {
            const char* name = SDL_JoystickNameForIndex(i);
            SDL_JoystickGUID guid = SDL_JoystickGetDeviceGUID(i);
            char guidText[33]{};
            SDL_JoystickGetGUIDString(guid, guidText, sizeof(guidText));
            const std::string_view deviceName = name ? name : "";
            const bool knownLayout = deviceName == "GO-Super Gamepad" ||
                std::string_view(guidText) == "1900bb3e4b4800000011000000010000";
            const bool rawAllowed = rawOverride ? std::string_view(rawOverride) == "1"
                                                : knownLayout && defaultMapping;
            const bool mapped = SDL_IsGameController(i) != 0;
            std::cerr << "R36S pad " << i << ": " << deviceName
                      << " guid=" << guidText << " mapped=" << mapped << '\n';
            if (rawAllowed) {
                joystick = SDL_JoystickOpen(i);
                if (joystick && SDL_JoystickNumButtons(joystick) >= 14) {
                    rawGoSuper = true;
                    std::cerr << "R36S input backend: raw GO-Super\n";
                    return;
                }
                if (joystick) SDL_JoystickClose(joystick);
                joystick = nullptr;
            }
            if (mapped && (pad = SDL_GameControllerOpen(i))) {
                joystick = SDL_GameControllerGetJoystick(pad);
                std::cerr << "R36S input backend: SDL GameController\n";
                return;
            }
        }
    };
    const auto closePad = [&]() {
        if (pad) SDL_GameControllerClose(pad);
        else if (joystick) SDL_JoystickClose(joystick);
        pad = nullptr;
        joystick = nullptr;
        rawGoSuper = false;
    };
    connectPad();
#else
    for (int i=0;i<SDL_NumJoysticks() && !pad;++i) if (SDL_IsGameController(i)) pad=SDL_GameControllerOpen(i);
#endif

    std::optional<pm2::ResourceProvider> pc98_audio_resources;
    std::unique_ptr<pm2::SdlAudioService> audio;
    try {
#ifndef PM2X_R36S_PORT
        if (SDL_InitSubSystem(SDL_INIT_AUDIO) != 0)
            throw std::runtime_error(SDL_GetError());
#endif
        pc98_audio_resources.emplace(pm2::ResourceProvider::open(pc98_root));
        audio = std::make_unique<pm2::SdlAudioService>(
            pc98_audio_resources.value());
        if (!audio->initialize()) {
            std::cerr << "audio disabled: " << audio->lastError() << "\n";
            audio.reset();
        } else {
            audio->setMuted(startMuted);
#ifdef PM2X_R36S_PORT
            audio->setVolumePercent(portSettings.volumePercent);
            std::cerr << "R36S game audio volume=" << portSettings.volumePercent
                      << "% output ceiling=4x (soft-limited) muted=" << audio->muted() << '\n';
#endif
        }
    } catch (const std::exception& ex) {
        std::cerr << "audio disabled: " << ex.what() << "\n";
        audio.reset();
    }
    pm2::AudioCommandConsumer audio_consumer;
    bool audio_session_valid=false;

    pm2::ShellState state; pm2::Image frame;
    pm2::PresentationInputViewport inputViewport;
    std::pair<int, int> mousePosition{-1, -1};
    pm2::Pc98MouseCursor mouseCursor;
#ifndef PM2X_R36S_PORT
    bool systemCursorHidden = false;
#endif
    std::string reportedRenderDiagnostic;
    pm2::HostClock host_clock(pm2::HostClock::Clock::now(),
        pm2::HostClock::Cadence::Pc98Default24kHz);
    pm2::HostFrameCache host_frame_cache;
    pm2::PhysicalInputReleaseGuard input_release_guard;
#ifdef PM2X_R36S_PORT
    pm2::R36SPortOverlay portOverlay;
    bool portResetRequested = false;
    std::array<bool, SDL_CONTROLLER_BUTTON_MAX> controllerButtonDown{};
    std::array<bool, SDL_CONTROLLER_BUTTON_MAX> discardedPadDown{};
    pm2::R36SHeldKeys heldPadKeys;
    std::optional<pm2::Pc98HostKey> heldVirtualKey;
    struct PadRepeatOwner {
        pm2::R36SNavigationRepeat timer;
        pm2::R36SPortMode mode{pm2::R36SPortMode::Game};
        pm2::SceneId scene{pm2::SceneId::RetailBoot};
        std::uint64_t generation{};
    };
    std::array<PadRepeatOwner, SDL_CONTROLLER_BUTTON_MAX> padRepeats{};
    bool displayedStretch43 = false;
    unsigned startupPadEdges = 0;
    bool selectChordConsumed = false;
    bool selectXChordLatched = false;
    bool startSelectChordLatched = false;
    bool padLeftTriggerDown = false;
    bool padRightTriggerDown = false;
    bool suppressLeftTriggerUntilRelease = false;
    bool suppressRightTriggerUntilRelease = false;
    bool sdlMouseLeftDown = false;
    bool sdlMouseRightDown = false;
    float controllerCursorX = 320.0F;
    float controllerCursorY = 240.0F;
    bool controllerCursorActive = false;
    auto controllerCursorLastUpdate = std::chrono::steady_clock::now();
    auto syncPortClockPause = [&]() {
        if (portOverlay.pausesGame()) host_clock.pause();
        else if (retail) pm2::syncHostClockModal(host_clock, retail->screenContext());
        else host_clock.resume();
    };
    auto rawControllerTriggerDown = [&](SDL_GameControllerAxis axis) {
        if (rawGoSuper)
            return SDL_JoystickGetButton(joystick,
                axis == SDL_CONTROLLER_AXIS_TRIGGERLEFT ? 6 : 7) != 0;
        return pad && SDL_GameControllerGetAxis(pad, axis) > 16000;
    };
    auto releasePortGameInput = [&]() {
        suppressLeftTriggerUntilRelease = suppressLeftTriggerUntilRelease ||
            rawControllerTriggerDown(SDL_CONTROLLER_AXIS_TRIGGERLEFT);
        suppressRightTriggerUntilRelease = suppressRightTriggerUntilRelease ||
            rawControllerTriggerDown(SDL_CONTROLLER_AXIS_TRIGGERRIGHT);
        if (retail) {
            retail->session().clearHostKeys();
            retail->session().setHostMouseButtons(false, false);
            retail->releaseSourceSelectorDrag();
        }
        sdlMouseLeftDown = false;
        sdlMouseRightDown = false;
        for (auto& repeat : padRepeats) repeat.timer.release();
        heldPadKeys.clear();
        heldVirtualKey.reset();
        portOverlay.clearHeldVirtualKey();
        input_release_guard.clear();
        padLeftTriggerDown = false;
        padRightTriggerDown = false;
    };
    // Platform settings control volume only; the original VM owns all music
    // selection, resource names, driver setup and checkpoint reconciliation.
    auto applyPortDebug = [&]() {
        if (retail)
            retail->session().setDeveloperShopsEnabled(developerShops || portSettings.debug);
        // The source developer latch is not a host per-frame diagnostic.
        // Geometry traces are explicitly opt-in via PM2X_GEOMETRY_TRACE_PATH;
        // never enable synchronous SD-card writes with the cheat toggle.
    };
    auto persistPortSettings = [&](int previousVolume, bool previousDebug) {
        std::string saveError;
        if (!portSettings.save(portConfigPath, saveError))
            std::cerr << "R36S settings save: " << saveError << '\n';
        if (audio && previousVolume != portSettings.volumePercent)
            audio->setVolumePercent(portSettings.volumePercent);
        if (previousDebug != portSettings.debug) applyPortDebug();
    };
#endif
    auto screenPointToFrame = [&](int logicalX, int logicalY) {
#ifdef PM2X_R36S_PORT
        return pm2::r36sScreenToFrame(logicalX, logicalY, displayedStretch43, inputViewport);
#else
        const auto pointer = pm2::sdl_logical_event_to_640x480(logicalX, logicalY);
        return pointer.inside_viewport ? std::pair{pointer.x, pointer.y} : std::pair{-1, -1};
#endif
    };
    auto updateHostMousePosition = [&](int logicalX, int logicalY, [[maybe_unused]] bool fromPad = false) {
        if (!retail) return;
        mousePosition = screenPointToFrame(logicalX, logicalY);
#ifdef PM2X_R36S_PORT
        const auto pointer = pm2::sdl_logical_event_to_640x480(logicalX, logicalY);
        if (!fromPad && mousePosition.first >= 0) {
            controllerCursorX = static_cast<float>(pointer.x);
            controllerCursorY = static_cast<float>(pointer.y);
            controllerCursorActive = false;
        }
#endif
        const auto [sourceX, sourceY] = inputViewport.toSource(
            mousePosition.first, mousePosition.second);
        if (sourceX >= 0 && sourceY >= 0)
            retail->session().setHostMousePosition(sourceX, sourceY);
    };

#ifdef PM2X_R36S_PORT
    auto moveControllerCursor = [&]() -> bool {
        const auto now = std::chrono::steady_clock::now();
        const float elapsed = std::clamp(
            std::chrono::duration<float>(now - controllerCursorLastUpdate).count(),
            0.0F, 0.05F);
        controllerCursorLastUpdate = now;
        if (!joystick || portOverlay.mode() != pm2::R36SPortMode::Game || elapsed <= 0.0F)
            return false;
        const auto normalizedAxis = [](Sint16 value) {
            return value < 0 ? static_cast<float>(value) / 32768.0F
                             : static_cast<float>(value) / 32767.0F;
        };
        const float axisX = normalizedAxis(rawGoSuper ? SDL_JoystickGetAxis(joystick, 0) :
            SDL_GameControllerGetAxis(pad, SDL_CONTROLLER_AXIS_LEFTX));
        const float axisY = normalizedAxis(rawGoSuper ? SDL_JoystickGetAxis(joystick, 1) :
            SDL_GameControllerGetAxis(pad, SDL_CONTROLLER_AXIS_LEFTY));
        const float magnitude = std::sqrt(axisX * axisX + axisY * axisY);
        const float deadzone = static_cast<float>(portSettings.mouseDeadzone) / 32767.0F;
        const bool wasActive = controllerCursorActive;
        if (magnitude > deadzone) {
            const float strength = std::clamp((magnitude - deadzone) /
                std::max(0.001F, 1.0F - deadzone), 0.0F, 1.0F);
            const float speed = 420.0F * portSettings.mouseSensitivity *
                                strength * strength;
            const float scale = speed * elapsed / magnitude;
            controllerCursorX = std::clamp(controllerCursorX + axisX * scale,
                                            0.0F, 639.0F);
            controllerCursorY += axisY * scale;
            controllerCursorActive = true;
        }
        const float minY = displayedStretch43 ? 0.0F : static_cast<float>(inputViewport.y);
        const float maxY = displayedStretch43 ? 479.0F : static_cast<float>(inputViewport.y + inputViewport.height - 1);
        controllerCursorY = std::clamp(controllerCursorY, minY, maxY);
        return controllerCursorActive && (!wasActive ||
            mousePosition != screenPointToFrame(static_cast<int>(controllerCursorX),
                                               static_cast<int>(controllerCursorY)));
    };
    suppressLeftTriggerUntilRelease =
        rawControllerTriggerDown(SDL_CONTROLLER_AXIS_TRIGGERLEFT);
    suppressRightTriggerUntilRelease =
        rawControllerTriggerDown(SDL_CONTROLLER_AXIS_TRIGGERRIGHT);
#endif
    auto sync_owner_to_scene=[&]() {
        if (!retail) return;
        // A scene intent may not overwrite an explicit Battle or Modal owner.
        // BATLE_MODE call/return is the only source of the battle transition;
        // the retained scene name cannot promote or demote it.
        if (retail->screenContext().owner() == pm2::HostScreenOwner::Modal ||
            retail->screenContext().baseOwner == pm2::HostScreenOwner::Battle ||
            state.scene == pm2::SceneId::MushaBattle) return;
        if (pm2::host_owner_for_scene(state.scene) == pm2::HostScreenOwner::Retail)
            retail->enterRetailPresentation();
        else
            retail->enterShellPresentation();
    };
    auto ensure_retail_boot=[&]() {
        const bool startupScene = state.scene == pm2::SceneId::RetailBoot ||
                                  state.scene == pm2::SceneId::RetailLoad;
        if (!startupScene || retail) return;
        try {
            // Generation is session-local, so a fresh RetailSession could reuse
            // a numeric generation from the previous one. Explicitly discard
            // all host-only caches/state before crossing that session boundary.
            host_frame_cache.invalidate();
            // start() publishes a serial-zero baseline; reconcile it before
            // the new command FIFO instead of resetting the hardware twice.
            audio_consumer.reset();
            audio_session_valid=false;
            retail=std::make_unique<pm2::RetailSession>(pc98_root);
            retail->enableOpeningPresentationSync();
#ifdef PM2X_R36S_PORT
            retail->session().setClassicSaveDirectory(portSaveDirectory);
#endif
            retail->session().setPc98GlyphAtlas(glyphs);
#ifdef PM2X_R36S_PORT
            applyPortDebug();
#else
            if (developerShops) retail->session().enableDeveloperShops();
#endif
            const auto capabilities = audio ? audio->sourceAudioCapabilities()
                                            : pm2::SourceAudioCapabilities{};
            if (audio) {
                for (int mode : {2, 0, 1}) {
                    if (!capabilities.supportsMusicMode(mode))
                        std::cerr << "PC-98 audio backend " << mode << ": "
                                  << capabilities.unavailableReason(mode) << '\n';
                }
            }
            retail->session().setSourceAudioCapabilities(capabilities);
            const bool reachedBoundary = pm2::start_retail_from_title(
                state, *retail, host_clock.tick60());
            if (!reachedBoundary) {
                std::cerr << "retail START.TXT did not reach the source Save/Load selector\n";
            }
        } catch (const std::exception& ex) {
            std::cerr << "retail core start failed: " << ex.what() << "\n";
            state.scene=pm2::SceneId::Quit;
            state.running=false;
            retail.reset();
        }
    };


    std::optional<pm2::NewGameSetupState> lastSetup;
    std::optional<pm2::NewGameSetupState> outgoingSetup;
    std::uint64_t setupTransitionStart{};
    bool setupEntering = false;
    constexpr std::uint64_t setupEntryTicks = 42; // FEDIN: 21 waits of 2.
    constexpr std::uint64_t setupOverlapHold = 60;
    constexpr std::uint64_t setupOverlapTicks = setupOverlapHold + 22;

    // Begin at the original PC-98 START selector.
    state.scene = pm2::SceneId::RetailBoot;
    ensure_retail_boot();

    while (state.running) {
        SDL_Event ev{};
#ifdef PM2X_R36S_PORT
        // Consume queued edges first, then reconcile with current device state.
        // Polled transitions go straight to the same handler as queued edges.
        int pollButton = 0;
        int pollRepeat = 0;
        bool padRepeatEvent = false;
        bool polling = false;
        bool padPointerEvent = false;
        bool padMotionSampled = false;
        int nextTrigger = 0;
        const auto nextInput = [&]() {
            padPointerEvent = false;
            padRepeatEvent = false;
            if (!polling && SDL_PollEvent(&ev)) return true;
            if (!joystick) return false;
            if (!polling) {
                polling = true;
                SDL_JoystickUpdate();
            }
            while (pollButton < static_cast<int>(goSuperRawButton.size())) {
                const int button = pollButton++;
                const bool pressed = rawGoSuper
                    ? (goSuperRawButton[button] < SDL_JoystickNumButtons(joystick) &&
                       SDL_JoystickGetButton(joystick, goSuperRawButton[button]) != 0)
                    : SDL_GameControllerGetButton(pad, static_cast<SDL_GameControllerButton>(button)) != 0;
                if (pressed == controllerButtonDown[button]) continue;
                ev = {};
                ev.type = pressed ? SDL_CONTROLLERBUTTONDOWN : SDL_CONTROLLERBUTTONUP;
                ev.cbutton.which = SDL_JoystickInstanceID(joystick);
                ev.cbutton.button = static_cast<Uint8>(button);
                return true;
            }
            while (pollRepeat < static_cast<int>(padRepeats.size())) {
                const auto button = pollRepeat++;
                auto& repeat = padRepeats[button];
                if (!repeat.timer.armed) continue;
                const auto generation = retail ? retail->screenContext().generation : 0;
                if (!controllerButtonDown[button] || discardedPadDown[button] ||
                    repeat.mode != portOverlay.mode() ||
                    (repeat.mode == pm2::R36SPortMode::Game &&
                     (repeat.scene != state.scene || repeat.generation != generation ||
                      (retail && retail->view().pendingInput == pm2::PendingInputKind::MushaField)))) {
                    repeat.timer.release();
                    continue;
                }
                if (!repeat.timer.poll(pm2::R36SNavigationRepeat::Clock::now())) continue;
                ev = {};
                ev.type = SDL_CONTROLLERBUTTONDOWN;
                ev.cbutton.which = SDL_JoystickInstanceID(joystick);
                ev.cbutton.button = static_cast<Uint8>(button);
                padRepeatEvent = true;
                return true;
            }
            // Deliver stick motion before clicks so the trigger hits the
            // same position the normal mouse handler just focused.
            if (!padMotionSampled) {
                padMotionSampled = true;
                if (moveControllerCursor()) {
                    ev = {};
                    ev.type = SDL_MOUSEMOTION;
                    ev.motion.x = static_cast<int>(controllerCursorX);
                    ev.motion.y = static_cast<int>(controllerCursorY);
                    padPointerEvent = true;
                    return true;
                }
            }
            if (portOverlay.mode() != pm2::R36SPortMode::Game) return false;
            while (nextTrigger < 2) {
                const bool right = nextTrigger++ == 1;
                auto& suppressed = right ? suppressRightTriggerUntilRelease
                                         : suppressLeftTriggerUntilRelease;
                const bool raw = rawControllerTriggerDown(right ? SDL_CONTROLLER_AXIS_TRIGGERRIGHT
                                                                : SDL_CONTROLLER_AXIS_TRIGGERLEFT);
                if (!raw) suppressed = false;
                const bool pressed = raw && !suppressed;
                if (pressed == (right ? padRightTriggerDown : padLeftTriggerDown)) continue;
                ev = {};
                ev.type = pressed ? SDL_MOUSEBUTTONDOWN : SDL_MOUSEBUTTONUP;
                ev.button.button = right ? SDL_BUTTON_RIGHT : SDL_BUTTON_LEFT;
                ev.button.x = static_cast<int>(controllerCursorX);
                ev.button.y = static_cast<int>(controllerCursorY);
                padPointerEvent = true;
                return true;
            }
            return false;
        };
        while (nextInput()) {
#else
        while (SDL_PollEvent(&ev)) {
#endif
            if (ev.type==SDL_QUIT) { state.running=false; break; }
#ifdef PM2X_R36S_PORT
            if (ev.type == SDL_JOYDEVICEADDED && !joystick)
                connectPad();
            if (ev.type == SDL_JOYDEVICEREMOVED && joystick &&
                SDL_JoystickInstanceID(joystick) == ev.jdevice.which) {
                closePad();
                controllerButtonDown.fill(false);
                discardedPadDown.fill(false);
                selectChordConsumed = selectXChordLatched = startSelectChordLatched = false;
                releasePortGameInput();
                connectPad();
            }
            if (rawGoSuper && !polling &&
                (ev.type == SDL_CONTROLLERBUTTONDOWN || ev.type == SDL_CONTROLLERBUTTONUP))
                continue;
            if (rawGoSuper && (ev.type == SDL_JOYBUTTONDOWN || ev.type == SDL_JOYBUTTONUP)) {
                if (ev.jbutton.which != SDL_JoystickInstanceID(joystick)) continue;
                const auto match = std::find(goSuperRawButton.begin(), goSuperRawButton.end(),
                                             ev.jbutton.button);
                if (match == goSuperRawButton.end()) continue;
                const bool pressed = ev.type == SDL_JOYBUTTONDOWN;
                const auto instance = ev.jbutton.which;
                ev = {};
                ev.type = pressed ? SDL_CONTROLLERBUTTONDOWN : SDL_CONTROLLERBUTTONUP;
                ev.cbutton.which = instance;
                ev.cbutton.button = static_cast<Uint8>(match - goSuperRawButton.begin());
            }
            if (ev.type == SDL_CONTROLLERBUTTONDOWN || ev.type == SDL_CONTROLLERBUTTONUP) {
                if (!joystick || ev.cbutton.which != SDL_JoystickInstanceID(joystick))
                    continue;
            }
            std::optional<ShellAction> mappedPadAction;
            const bool pointerEvent = ev.type == SDL_FINGERDOWN || ev.type == SDL_MOUSEMOTION ||
                ev.type == SDL_MOUSEBUTTONDOWN || ev.type == SDL_MOUSEBUTTONUP;
            if (pointerEvent && portOverlay.mode() != pm2::R36SPortMode::Game) continue;
            // Some fullscreen drivers emit mouse motion when focus or the
            // system cursor changes. A physical click hands ownership back.
            if (controllerCursorActive && !padPointerEvent && ev.type == SDL_MOUSEMOTION)
                continue;
#endif
            if (ev.type == SDL_KEYDOWN && !ev.key.repeat &&
                ev.key.keysym.sym == SDLK_F9) {
                if (audio) audio->setMuted(!audio->muted());
                continue;
            }

            // The child does not run its next picker during the palette wait.
#ifdef PM2X_R36S_PORT
            bool sourcePaletteBlocksInput = false;
#endif
            if (retail && retail->view().pendingInput == pm2::PendingInputKind::NewGameSetup) {
                const auto stage = retail->view().newGameSetup.stage;
                const auto elapsed = host_clock.tick60() - setupTransitionStart;
                const bool transitionPending = !lastSetup || lastSetup->stage != stage ||
                    (setupEntering && elapsed < setupEntryTicks) ||
                    (outgoingSetup && elapsed < setupOverlapTicks);
                bool portMenuButton = false;
#ifdef PM2X_R36S_PORT
                if (ev.type == SDL_CONTROLLERBUTTONDOWN) {
                    const int button = static_cast<int>(ev.cbutton.button);
                    portMenuButton = button == SDL_CONTROLLER_BUTTON_START ||
                        button == SDL_CONTROLLER_BUTTON_BACK ||
                        (button == SDL_CONTROLLER_BUTTON_X &&
                         controllerButtonDown[SDL_CONTROLLER_BUTTON_BACK]);
                }
#endif
#ifdef PM2X_R36S_PORT
                sourcePaletteBlocksInput = transitionPending;
                pm2::Pc98HostKey transitionKey{};
                const bool timerKey = ((ev.type == SDL_CONTROLLERBUTTONDOWN ||
                    ev.type == SDL_CONTROLLERBUTTONUP) &&
                    portSettings.keyForButton(ev.cbutton.button, transitionKey) &&
                    transitionKey == pm2::Pc98HostKey::F3) ||
                    ((ev.type == SDL_KEYDOWN || ev.type == SDL_KEYUP) &&
                     ev.key.keysym.sym == SDLK_F3);
                const bool sourceInputBlocked = transitionPending && !portMenuButton && !timerKey &&
                    portOverlay.mode() == pm2::R36SPortMode::Game;
                if (ev.type == SDL_CONTROLLERBUTTONDOWN || ev.type == SDL_CONTROLLERBUTTONUP) {
                    const auto b = ev.cbutton.button;
                    if (b < controllerButtonDown.size() && pm2::r36sDiscardPadEdge(
                            ev.type == SDL_CONTROLLERBUTTONDOWN, sourceInputBlocked,
                            controllerButtonDown[b], discardedPadDown[b])) continue;
                }
                if (sourceInputBlocked && padPointerEvent && ev.type == SDL_MOUSEBUTTONDOWN) {
                    (ev.button.button == SDL_BUTTON_RIGHT ? suppressRightTriggerUntilRelease
                                                          : suppressLeftTriggerUntilRelease) = true;
                    continue;
                }
                if (sourceInputBlocked &&
#else
                if (transitionPending && !portMenuButton &&
                    !((ev.type == SDL_KEYDOWN || ev.type == SDL_KEYUP) && ev.key.keysym.sym == SDLK_F3) &&
#endif
                    (ev.type == SDL_MOUSEBUTTONDOWN || ev.type == SDL_FINGERDOWN ||
                     ev.type == SDL_KEYDOWN || ev.type == SDL_CONTROLLERBUTTONDOWN))
                    continue;
            }

            bool physicalMouseButtonEvent = false;
            bool physicalMouseButtonDown = false;
            bool nextPhysicalLeftDown = false;
            bool nextPhysicalRightDown = false;

            if (retail && ev.type == SDL_WINDOWEVENT &&
                ev.window.event == SDL_WINDOWEVENT_FOCUS_LOST) {
                retail->session().clearHostKeys();
                retail->session().setHostMouseButtons(false, false);
                retail->releaseSourceSelectorDrag();
#ifdef PM2X_R36S_PORT
                // SDL background joystick events are enabled on ArkOS. A
                // fullscreen focus notification is not a physical pad UP.
                sdlMouseLeftDown = sdlMouseRightDown = false;
                input_release_guard.clear();
#endif
            }
            if (retail && (ev.type == SDL_KEYDOWN || ev.type == SDL_KEYUP)) {
#ifdef PM2X_R36S_PORT
                if (portOverlay.mode() != pm2::R36SPortMode::Game) continue;
#endif
                pm2::Pc98HostKey hostKey{};
                if (pc98_host_key_from_sdl_symbol(ev.key.keysym.sym, hostKey)) {
                    if (retail->setHostKeyPressedAt(
                            hostKey, ev.type == SDL_KEYDOWN,
                            host_clock.tick60())) {
                        if (retail->stopRequested()) {
                            state.scene = pm2::SceneId::Quit;
                            state.running = false;
                            break;
                        }
                        pm2::sync_shell_to_retail(
                            state, retail->view(), retail->screenContext());
                        continue;
                    }
                }
            }
#ifdef PM2X_R36S_PORT
            const bool r36sControllerEvent = ev.type == SDL_CONTROLLERBUTTONDOWN ||
                                             ev.type == SDL_CONTROLLERBUTTONUP;
            if (r36sControllerEvent) {
                const auto button = ev.cbutton.button;
                const bool pressed = ev.type == SDL_CONTROLLERBUTTONDOWN;
                if (button >= controllerButtonDown.size()) continue;
                if (padRepeatEvent) {
                    if (portOverlay.mode() != pm2::R36SPortMode::Game) {
                        const int previousVolume = portSettings.volumePercent;
                        const bool previousDebug = portSettings.debug;
                        const auto result = portOverlay.handleButton(button, true, portSettings);
                        if (result.settingsChanged) persistPortSettings(previousVolume, previousDebug);
                        continue;
                    }
                    const auto key = heldPadKeys.key(button);
                    ShellAction action{};
                    if (!key || !host_key_action(*key, action)) continue;
                    mappedPadAction = action;
                } else {
                    if (pm2::r36sDiscardPadEdge(pressed, false, controllerButtonDown[button],
                                                discardedPadDown[button])) continue;
                    if (controllerButtonDown[button] == pressed) continue;
                    controllerButtonDown[button] = pressed;
                    padRepeats[button].timer.release();
                    const bool traceEdge = startupPadEdges < 16;
                    if (startupPadEdges < 16) ++startupPadEdges;
                    if (traceEdge)
                        std::cerr << "R36S controller edge: SDL button=" << static_cast<int>(button)
                                  << " state=" << (pressed ? "down" : "up") << '\n';
                    const bool startDown = controllerButtonDown[SDL_CONTROLLER_BUTTON_START];
                    const bool selectDown = controllerButtonDown[SDL_CONTROLLER_BUTTON_BACK];
                    const bool xDown = controllerButtonDown[SDL_CONTROLLER_BUTTON_X];
                    const auto previousMode = portOverlay.mode();
                    bool chordHandled = false;

                    if (startDown && selectDown && !startSelectChordLatched) {
                        portOverlay.openExitConfirm();
                        startSelectChordLatched = true;
                        selectChordConsumed = true;
                        chordHandled = true;
                    } else if (selectDown && xDown && !startDown &&
                               !selectXChordLatched) {
                        portOverlay.openSettings();
                        selectXChordLatched = true;
                        selectChordConsumed = true;
                        chordHandled = true;
                    }

                    if (button == SDL_CONTROLLER_BUTTON_START && !pressed)
                        startSelectChordLatched = false;
                    if ((button == SDL_CONTROLLER_BUTTON_BACK ||
                         button == SDL_CONTROLLER_BUTTON_X) && !pressed)
                        selectXChordLatched = false;

                    if (!chordHandled && previousMode == pm2::R36SPortMode::Game &&
                        button == SDL_CONTROLLER_BUTTON_START && pressed) {
                        portOverlay.openSettings();
                        chordHandled = true;
                    } else if (!chordHandled &&
                               previousMode == pm2::R36SPortMode::Game &&
                               button == SDL_CONTROLLER_BUTTON_BACK && pressed) {
                        chordHandled = true;
                    } else if (!chordHandled &&
                               previousMode == pm2::R36SPortMode::Game &&
                               button == SDL_CONTROLLER_BUTTON_BACK && !pressed) {
                        if (!selectChordConsumed) portOverlay.toggleKeyboard();
                        selectChordConsumed = false;
                        chordHandled = true;
                    }

                    const int previousVolume = portSettings.volumePercent;
                    const bool previousDebug = portSettings.debug;
                    pm2::R36SPortInputResult portInput;
                    if (!chordHandled && previousMode != pm2::R36SPortMode::Game)
                        portInput = portOverlay.handleButton(button, pressed, portSettings);
                    if (portInput.keyChanged && retail && (!portInput.keyDown || !sourcePaletteBlocksInput)) {
                        if (portInput.keyDown) heldVirtualKey = portInput.key;
                        else heldVirtualKey.reset();
                        const bool accepted = retail->setHostKeyPressedAt(
                            portInput.key, portInput.keyDown, host_clock.tick60());
                        if (accepted) {
                            pm2::sync_shell_to_retail(
                                state, retail->view(), retail->screenContext());
                        } else if (portInput.keyDown) {
                            ShellAction action{};
                            if (host_key_action(portInput.key, action)) mappedPadAction = action;
                        }
                        if (retail->stopRequested()) {
                            state.scene = pm2::SceneId::Quit;
                            state.running = false;
                            break;
                        }
                    }
                    if (portInput.settingsChanged) {
                        persistPortSettings(previousVolume, previousDebug);
                    }
                    if (portInput.quitRequested || portInput.resetRequested) {
                        portResetRequested = portInput.resetRequested;
                        state.scene = pm2::SceneId::Quit;
                        state.running = false;
                    }

                    if (!chordHandled && previousMode == pm2::R36SPortMode::Game &&
                        button != SDL_CONTROLLER_BUTTON_START &&
                        button != SDL_CONTROLLER_BUTTON_BACK) {
                        pm2::Pc98HostKey hostKey{};
                        const auto previousKey = heldPadKeys.key(button);
                        const bool mapped = pressed ? portSettings.keyForButton(button, hostKey)
                                                    : previousKey.has_value();
                        if (!pressed && previousKey) hostKey = *previousKey;
                        if (mapped) {
                            const bool wasHeld = heldPadKeys.held(hostKey);
                            heldPadKeys.set(button, pressed ? std::optional{hostKey} : std::nullopt);
                            const bool nowHeld = heldPadKeys.held(hostKey);
                            const bool accepted = wasHeld == nowHeld || (retail && retail->setHostKeyPressedAt(
                                hostKey, nowHeld, host_clock.tick60()));
                            if (accepted) {
                                pm2::sync_shell_to_retail(
                                    state, retail->view(), retail->screenContext());
                            }
                            ShellAction action{};
                            if (!accepted && pressed && host_key_action(hostKey, action))
                                mappedPadAction = action;
                            if (traceEdge)
                                std::cerr << "R36S host key=" << static_cast<int>(hostKey)
                                          << " source_handled=" << accepted
                                          << " menu_action=" << mappedPadAction.has_value() << '\n';
                            if (retail && retail->stopRequested()) {
                                state.scene = pm2::SceneId::Quit;
                                state.running = false;
                                break;
                            }
                        }
                    }

                    if (portOverlay.mode() != previousMode) {
                        releasePortGameInput();
                        syncPortClockPause();
                    } else if (pressed && !chordHandled) {
                        const bool overlayNav = previousMode != pm2::R36SPortMode::Game &&
                            (button == SDL_CONTROLLER_BUTTON_DPAD_UP ||
                             button == SDL_CONTROLLER_BUTTON_DPAD_DOWN ||
                             button == SDL_CONTROLLER_BUTTON_DPAD_LEFT ||
                             button == SDL_CONTROLLER_BUTTON_DPAD_RIGHT);
                        const bool gameNav = previousMode == pm2::R36SPortMode::Game &&
                            mappedPadAction && *mappedPadAction != ShellAction::Confirm &&
                            *mappedPadAction != ShellAction::Back;
                        if (overlayNav || gameNav) {
                            auto& repeat = padRepeats[button];
                            repeat.mode = previousMode;
                            repeat.scene = state.scene;
                            repeat.generation = retail ? retail->screenContext().generation : 0;
                            repeat.timer.press(pm2::R36SNavigationRepeat::Clock::now());
                        }
                    }
                    if (button == SDL_CONTROLLER_BUTTON_BACK && !pressed) {
                        selectChordConsumed = false;
                        startSelectChordLatched = false;
                    }
                    if (button == SDL_CONTROLLER_BUTTON_X && !pressed && !selectDown)
                        selectXChordLatched = false;
                } // physical edge (not navigation repeat)
            }
#endif
            if (retail &&
                (ev.type == SDL_MOUSEBUTTONDOWN ||
                 ev.type == SDL_MOUSEBUTTONUP) &&
                ev.button.which != SDL_TOUCH_MOUSEID) {
                const auto previous = retail->session().hostMouseState();
                bool leftDown = previous.physicalLeftDown;
                bool rightDown = previous.physicalRightDown;
                const bool pressed = ev.type == SDL_MOUSEBUTTONDOWN;
#ifdef PM2X_R36S_PORT
                if (ev.button.button == SDL_BUTTON_LEFT)
                    (padPointerEvent ? padLeftTriggerDown : sdlMouseLeftDown) = pressed;
                if (ev.button.button == SDL_BUTTON_RIGHT)
                    (padPointerEvent ? padRightTriggerDown : sdlMouseRightDown) = pressed;
                leftDown = sdlMouseLeftDown || padLeftTriggerDown;
                rightDown = sdlMouseRightDown || padRightTriggerDown;
#else
                if (ev.button.button == SDL_BUTTON_LEFT) leftDown = pressed;
                if (ev.button.button == SDL_BUTTON_RIGHT) rightDown = pressed;
#endif
                physicalMouseButtonEvent = true;
                physicalMouseButtonDown = pressed;
                nextPhysicalLeftDown = leftDown;
                nextPhysicalRightDown = rightDown;
                if (!leftDown && !rightDown) retail->releaseSourceSelectorDrag();
#ifdef PM2X_R36S_PORT
                if (padPointerEvent) controllerCursorActive = true;
                if (padPointerEvent || pressed || !controllerCursorActive)
                    updateHostMousePosition(ev.button.x, ev.button.y, padPointerEvent);
#else
                updateHostMousePosition(ev.button.x, ev.button.y);
#endif
            }

            int physical_token = 0;
            bool physical_down = false;
            if (physical_transition(ev, physical_token, physical_down)) {
#ifdef PM2X_R36S_PORT
                if (padPointerEvent) physical_token += 0x10000;
#endif
                const auto owner = retail ? retail->screenContext().owner()
                                          : pm2::HostScreenOwner::Shell;
                const auto generation = retail ? retail->screenContext().generation : 0;
                if (input_release_guard.crossedContext(physical_token, physical_down,
                                                       owner, generation, state.scene)) {
                    if (retail && physicalMouseButtonEvent &&
                        !physicalMouseButtonDown) {
                        retail->session().setHostMouseButtons(
                            nextPhysicalLeftDown, nextPhysicalRightDown);
                    }
                    continue;
                }
                // P1.5 semantic actions are DOWN-driven. UP is observed only
                // to retire the remembered physical owner.
                if (!physical_down) {
                    if (retail && physicalMouseButtonEvent &&
                        (retail->view().pendingHostWait == pm2::PendingHostWaitKind::UserAck ||
                         retail->view().pendingHostWait == pm2::PendingHostWaitKind::MouseButton) &&
                        (retail->view().pendingNative == "MUSWAT" ||
                         retail->view().pendingNative == "TXF" ||
                         retail->view().pendingNative == "WAITU" ||
                         retail->view().pendingNative == "TXPAUSE" ||
                         retail->view().pendingNative == "PTLD" ||
                         retail->view().pendingNative == "PTLA")) {
                        (void)retail->setHostMouseButtonsAt(
                            nextPhysicalLeftDown, nextPhysicalRightDown,
                            host_clock.tick60());
                        pm2::sync_shell_to_retail(
                            state, retail->view(), retail->screenContext());
                    } else if (retail && physicalMouseButtonEvent) {
                        const bool pageWait=retail->session().itemPageReleasePending();
                        retail->session().setHostMouseButtons(
                            nextPhysicalLeftDown, nextPhysicalRightDown);
                        if(pageWait && !retail->session().itemPageReleasePending()) {
                            const auto [lx,ly]=inputViewport.toSource(mousePosition.first,mousePosition.second);
                            (void)pm2::focus_retail_ui_pointer_at(state,*retail,lx,ly);
                        }
                    }
                    continue;
                }
            }
#ifdef PM2X_R36S_PORT
            if (r36sControllerEvent && !mappedPadAction) continue;
#endif

            if (retail && physicalMouseButtonEvent &&
                physicalMouseButtonDown &&
                retail->setHostMouseButtonsAt(
                    nextPhysicalLeftDown, nextPhysicalRightDown,
                    host_clock.tick60())) {
                pm2::sync_shell_to_retail(
                    state, retail->view(), retail->screenContext());
                continue;
            }

            if (ev.type == SDL_FINGERDOWN) {
                int ww = 640, wh = 480;
                SDL_GetWindowSize(window, &ww, &wh);
                const auto point = pm2::sdl_touch_to_logical_640x480(
                    ev.tfinger.x, ev.tfinger.y, {0, 0, ww, wh});
                const auto framePoint = point.inside_viewport
                    ? screenPointToFrame(point.x, point.y) : std::pair{-1, -1};
                const auto [lx, ly] = inputViewport.toSource(
                    framePoint.first, framePoint.second);
                if (retail && pm2::route_retail_ui_pointer_at(
                                  state, *retail, lx, ly,
                                  host_clock.tick60())) {
                    continue;
                }
                sync_owner_to_scene();
                continue;
            }

            if (ev.type == SDL_MOUSEMOTION &&
                ev.motion.which == SDL_TOUCH_MOUSEID) {
                continue;
            }
            if (ev.type == SDL_MOUSEMOTION && retail) {
#ifdef PM2X_R36S_PORT
                updateHostMousePosition(ev.motion.x, ev.motion.y, padPointerEvent);
#else
                updateHostMousePosition(ev.motion.x, ev.motion.y);
#endif
                const auto [lx, ly] = inputViewport.toSource(
                    mousePosition.first, mousePosition.second);
                if (pm2::focus_retail_ui_pointer_at(
                        state, *retail, lx, ly, host_clock.tick60())) continue;
            }
            if (ev.type==SDL_MOUSEBUTTONDOWN &&
                ev.button.which == SDL_TOUCH_MOUSEID) {
                continue;
            }
            if (retail && ev.type==SDL_MOUSEBUTTONDOWN && ev.button.button==SDL_BUTTON_RIGHT &&
                (retail->view().pendingInput==pm2::PendingInputKind::MainMenu ||
                 retail->view().pendingInput==pm2::PendingInputKind::SaveLoad ||
                 (retail->view().pendingInput==pm2::PendingInputKind::Dialog &&
                  ((retail->view().pendingItemSelectorType>=1 && retail->view().pendingItemSelectorType<=4) ||
                   retail->view().pendingNative=="SLCT" ||
                   retail->view().pendingNative=="SLCTX" ||
                   retail->view().pendingNative=="WWMUSYA")))) {
                const auto [lx,ly]=inputViewport.toSource(mousePosition.first,mousePosition.second);
                if(pm2::route_retail_ui_pointer_at(state,*retail,lx,ly,host_clock.tick60()))continue;
            }
            if (ev.type==SDL_MOUSEBUTTONDOWN && ev.button.button==SDL_BUTTON_LEFT) {
                mousePosition = screenPointToFrame(ev.button.x, ev.button.y);
                const auto [lx, ly] = inputViewport.toSource(
                    mousePosition.first, mousePosition.second);
                if (retail) {
                    if (pm2::route_retail_ui_pointer_at(
                            state, *retail, lx, ly, host_clock.tick60()))
                        continue;
                }
                sync_owner_to_scene();
                continue;
            }
            ShellAction action{};
#ifdef PM2X_R36S_PORT
            if (mappedPadAction ? (action = *mappedPadAction, true) : event_action(ev, action)) {
#else
            if (event_action(ev,action)) {
#endif
                const auto hostTick = host_clock.tick60();
                if (retail && pm2::dismiss_empty_battle_modal_on_back(*retail,
                                                                      action)) {
                    continue;
                }
                if (retail && route_save_load_modal_action(state, *retail, action, hostTick)) {
                    continue;
                }
                if (retail && pm2::route_retail_ui_action(
                                  state, *retail, action, hostTick)) {
                    continue;
                }
                if (retail && retail->screenContext().owner() ==
                                  pm2::HostScreenOwner::Battle &&
                    pm2::submit_retail_battle_action(state, *retail, action,
                                                     hostTick)) {
                    continue;
                }
                if (retail && route_retail_action(state,*retail,action,hostTick)) {
                    continue;
                }
                pm2::handle_action(state,action);
                ensure_retail_boot();
                sync_owner_to_scene();
            }
        }
        if (!state.running) break;
        if (retail) {
#ifdef PM2X_R36S_PORT
            syncPortClockPause();
            const bool portMenuPausesGame = portOverlay.pausesGame();
            if (!portMenuPausesGame) {
                // The VM may reset its input object on restart, and a window
                // focus notification may clear it. Reassert only missing held
                // levels, not synthetic DOWN/UP pairs or shell actions.
                for (std::size_t i = 0; i < pm2::Pc98HostInput::keyCount; ++i) {
                    const auto key = static_cast<pm2::Pc98HostKey>(i);
                    if ((heldPadKeys.held(key) || heldVirtualKey == key) &&
                        !retail->session().hostKeyPressed(key))
                        retail->session().setHostKeyPressed(key, true);
                }
                if (portOverlay.mode() == pm2::R36SPortMode::Game) {
                    const auto raw = retail->session().hostPhysicalButtons();
                    const bool left = padLeftTriggerDown || sdlMouseLeftDown;
                    const bool right = padRightTriggerDown || sdlMouseRightDown;
                    if (raw.leftDown != left || raw.rightDown != right)
                        retail->session().setHostMouseButtons(left, right);
                }
            }
#else
            pm2::syncHostClockModal(host_clock, retail->screenContext());
#endif
            const auto frameTick = host_clock.tick60();
            const auto progress = retail->progress();
            if (retail->shouldExitApplication()) {
                state.scene = pm2::SceneId::Quit;
                state.running = false;
            } else if (progress.kind == pm2::RetailProgressKind::Fault ||
                progress.kind == pm2::RetailProgressKind::UnclassifiedYield) {
                error = "PC-98 retail execution stopped in " +
                        progress.sourceScript;
                if (progress.sourceLocation) {
                    error += ":" +
                             std::to_string(progress.sourceLocation->line);
                }
                error += " [" + progress.nativeName + "]: " +
                         progress.detail;
                std::cerr << error << "\n";
                state.running = false;
            }
#ifdef PM2X_R36S_PORT
            else if (!portMenuPausesGame && retail->pumpFrameAt(frameTick)) {
#else
            else if (retail->pumpFrameAt(frameTick)) {
#endif
                pm2::sync_shell_to_retail(state, retail->view(), retail->screenContext());
            }
            if ((retail->screenContext().owner() == pm2::HostScreenOwner::Modal &&
                 retail->screenContext().modal == pm2::HostScreenModal::SaveLoad) ||
                (retail->view().pendingItemSelectorType >= 1 &&
                 retail->view().pendingItemSelectorType <= 4 &&
                 retail->view().pendingInput == pm2::PendingInputKind::Dialog &&
                 state.ui_focus_semantic_id != pm2::kNoUiFocusSemanticId)) {
                (void)pm2::normalize_retail_ui_focus(state, *retail);
            }
        } else if (host_clock.paused()) {
            host_clock.resume();
        }
        if (!state.running) break; // M_EXIT / teardown, not another PCM batch.
        if (audio) {
            auto audioBatch = audio->lockCommandBatch();
            if (retail) {
                auto commands = retail->session().takeAudioCommands();
                auto restored = retail->session().takeAudioRestoreBaseline();
                if (restored) {
                    audio_consumer.reconcile(*restored, *audio);
                } else if (!audio_session_valid) {
                    if (commands.empty()) audio_consumer.reconcile(retail->view().audio, *audio);
                    else audio_consumer.reset();
                }
                for (const auto& command : commands) {
                    const auto previousError = audio->lastError();
                    if (audio_consumer.consume(command, *audio) && !audio->lastError().empty() &&
                        (audio->lastError() != previousError ||
                         command.command == pm2::RetailAudioCommandKind::InitializeSourceMidi)) {
                        std::cerr << "PC-98 audio command " << command.serial << " ("
                                  << command.sourceScript << ':' << command.sourceLine << "): "
                                  << audio->lastError() << '\n';
                    }
                }
                audio_session_valid = true;
            } else if (audio_session_valid) {
                audio->resetSession(2); audio_consumer.reset(); audio_session_valid=false;
            }
            audio->update();
        }
        const auto now = host_clock.tick60();
        const auto* liveSetup = retail &&
            retail->view().pendingInput == pm2::PendingInputKind::NewGameSetup
            ? &retail->view().newGameSetup : nullptr;
        if (!liveSetup) {
            lastSetup.reset();
            outgoingSetup.reset();
            setupEntering = false;
        } else {
            const int record = pm2::pc98NameSetupPaletteRecord(liveSetup->stage);
            if (!lastSetup) {
                setupEntering = true;
                setupTransitionStart = now;
            } else if (pm2::pc98NameSetupPaletteRecord(lastSetup->stage) != record) {
                outgoingSetup = *lastSetup;
                setupEntering = false;
                setupTransitionStart = now;
            }
            lastSetup = *liveSetup;
        }

        std::optional<pm2::Pc98PaletteTable> setupPalette;
        const auto elapsed = now - setupTransitionStart;
        if (setupEntering && elapsed >= setupEntryTicks) setupEntering = false;
        if (outgoingSetup && elapsed >= setupOverlapTicks) outgoingSetup.reset();
        if (setupEntering) {
            setupPalette = pm2::pc98ResidentPaletteBank()[14];
            const auto brightness = static_cast<std::uint16_t>(
                elapsed < 2 ? 0 : (elapsed / 2 - 1) * 5);
            for (auto& color : setupPalette->sourceHsb)
                color = pm2::asm98::editPaletteColor(color, {0, 100, brightness, 0});
        } else if (outgoingSetup) {
            // COLOR_OL leaves the outgoing page in place until all 22
            // PLTOLT calls finish. The first call displays the start
            // palette; the 21st installs the exact destination table.
            const auto& palettes = pm2::pc98ResidentPaletteBank();
            setupPalette = palettes[pm2::pc98NameSetupPaletteRecord(outgoingSetup->stage)];
            const auto& end = palettes[pm2::pc98NameSetupPaletteRecord(liveSetup->stage)];
            const auto step = elapsed <= setupOverlapHold ? 0 :
                static_cast<int>(elapsed - setupOverlapHold - 1);
            if (step >= 20) {
                setupPalette = end;
            } else {
                const auto mix = [step](int from, int to) {
                    const int delta = ((to - from) * 64) / 20;
                    return static_cast<std::uint16_t>((from * 64 + delta * step) >> 6);
                };
                for (std::size_t i = 0; i < setupPalette->sourceHsb.size(); ++i) {
                    auto& from = setupPalette->sourceHsb[i];
                    const auto& to = end.sourceHsb[i];
                    from = {mix(from.hue, to.hue), mix(from.saturation, to.saturation),
                            mix(from.brightness, to.brightness)};
                }
            }
        }
        if (!render_frame(state, retail ? &retail->screenContext() : nullptr,
                          retail ? &retail->view() : nullptr, frame, error,
                          glyphs,
                          retail ? &retail->visualCatalog() : nullptr,
                          &host_frame_cache, &inputViewport,
                          outgoingSetup ? &*outgoingSetup : nullptr,
                          setupPalette ? &*setupPalette : nullptr)) {
            std::cerr<<error<<"\n"; break;
        }
        if (error != reportedRenderDiagnostic) {
            if (!error.empty()) std::cerr << error << "\n";
            reportedRenderDiagnostic = error;
        }
        [[maybe_unused]] bool cursorDrawn = false;
        if (retail && retail->sourceTextWaitCursorVisible()) {
            const auto [xByte, yScanline] =
                retail->sourceTextWaitCursorOrigin();
            const auto& view = retail->view();
            const auto palette = pm2::resolve_pc98_display_palette(
                view.palette, view.pc98DisplayMode);
            cursorDrawn = mouseCursor.drawTextWait(
                frame, palette, xByte, yScanline,
                retail->sourceTextWaitCursorOn(), inputViewport);
        }
        bool gamepadCursor = false;
#ifdef PM2X_R36S_PORT
        displayedStretch43 = pm2::r36sStretchSource(portSettings.stretch43, inputViewport);
        gamepadCursor = joystick && controllerCursorActive;
#endif
        if (!setupPalette && retail && retail->sourceMouseCursorVisible() &&
            (gamepadCursor || SDL_GetMouseFocus() == window)) {
            if (!gamepadCursor) {
                int windowX = 0, windowY = 0;
                SDL_GetMouseState(&windowX, &windowY);
#ifdef PM2X_R36S_PORT
                int ww = 0, wh = 0;
                SDL_GetWindowSize(window, &ww, &wh);
                const auto point = pm2::sdl_pointer_to_logical_640x480(
                    windowX, windowY, pm2::r36sWindowViewport(ww, wh));
                mousePosition = point.inside_viewport
                    ? screenPointToFrame(point.x, point.y) : std::pair{-1, -1};
#else
                float logicalX = -1, logicalY = -1;
                SDL_RenderWindowToLogical(renderer, windowX, windowY,
                                           &logicalX, &logicalY);
                mousePosition = screenPointToFrame(
                    static_cast<int>(std::floor(logicalX)),
                    static_cast<int>(std::floor(logicalY)));
#endif
            }
            const auto& view = retail->view();
            const auto palette = pm2::resolve_pc98_display_palette(
                view.palette, view.pc98DisplayMode);
            auto drawPosition = mousePosition;
#ifdef PM2X_R36S_PORT
            if (gamepadCursor)
                drawPosition = screenPointToFrame(static_cast<int>(controllerCursorX),
                                                  static_cast<int>(controllerCursorY));
#endif
            const bool sourceFieldCursor = view.pendingInput == pm2::PendingInputKind::MushaField &&
                retail->session().runtime().variable("FLAG_DIRSL_OPEN") != 0;
            if (sourceFieldCursor) {
                // MUSAREA and ADJMOV constrain the original field pointer.
                const auto& mouse = retail->session().hostMouseState();
                drawPosition = {inputViewport.x + mouse.x, inputViewport.y + mouse.y};
            }
            cursorDrawn = mouseCursor.draw(frame, palette, drawPosition.first,
                                           drawPosition.second, inputViewport, sourceFieldCursor) ||
                          cursorDrawn;
        }
#ifdef PM2X_R36S_PORT
        // A hidden source cursor (palette transitions, text waits, opening,
        // or an off-screen pointer) must not reveal SDL's default cursor.
        // Reassert the hide state if a video backend changes it.
        if (SDL_ShowCursor(-1) > 0) SDL_ShowCursor(0);
#else
        const bool hideSystemCursor = cursorDrawn || gamepadCursor;
        if (hideSystemCursor != systemCursorHidden) {
            SDL_ShowCursor(hideSystemCursor ? 0 : 1);
            systemCursorHidden = hideSystemCursor;
        }
#endif
        if (SDL_UpdateTexture(texture,nullptr,frame.pixels.data(),int(frame.width*4)) != 0) {
            std::cerr << SDL_GetError() << '\n';
            break;
        }
#ifdef PM2X_R36S_PORT
        if (draw_sdl_frame(renderer, texture, displayedStretch43) != 0) {
#else
        if (draw_sdl_frame(renderer, texture) != 0) {
#endif
            std::cerr << SDL_GetError() << '\n';
            break;
        }
#ifdef PM2X_R36S_PORT
        portOverlay.draw(renderer, portSettings);
#endif
        SDL_RenderPresent(renderer);
#ifdef PM2X_R36S_PORT
        if (retail && portOverlay.mode() == pm2::R36SPortMode::Game)
            retail->notifyFramePresented();
#else
        if (retail) retail->notifyFramePresented();
#endif
#ifdef PM2X_R36S_PORT
        if (!rendererHasVsync) SDL_Delay(16);
#else
        SDL_Delay(8);
#endif
    }

#ifdef PM2X_R36S_PORT
    closePad();
#else
    if (pad) SDL_GameControllerClose(pad);
#endif
#ifndef PM2X_R36S_PORT
    if (systemCursorHidden) SDL_ShowCursor(1);
#endif
    audio.reset();
    SDL_DestroyTexture(texture); SDL_DestroyRenderer(renderer); SDL_DestroyWindow(window); SDL_Quit();
#ifdef PM2X_R36S_PORT
    if (portResetRequested) return 75;
#endif
    return 0;
}
