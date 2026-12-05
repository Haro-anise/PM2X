#include "pm2/retail_shell_bridge.hpp"
#include "pm2/new_game_setup.hpp"
#include "pm2/pc98_layout.hpp"
#include "pm2/startup_selector.hpp"
#include "pm2/ui_focus.hpp"
#include "pm2/ui_input_router.hpp"
#include "pm2/ui_layout_registry.hpp"
#include "pm2/pc98_host_layout.hpp"

#include <array>
#include <algorithm>
#include <optional>
#include <string>

namespace pm2 {

SceneId scene_for_retail_view(const PM2GameStateView& view) noexcept {
    if (view.pendingInput == PendingInputKind::MainMenu) return SceneId::MainRoom;
    if (view.pendingInput == PendingInputKind::Dialog) return SceneId::RetailDialog;
    if (view.pendingInput == PendingInputKind::MushaField && view.musha.active)
        return SceneId::MushaField;
    return SceneId::RetailBoot;
}

namespace {

bool diskSlotSelectable(const PM2GameStateView& view, int selection) {
    if(selection>=11)return selection<=10+view.disk.sideMenuLines;
    if (selection < 1 || selection > 10) return false;
    // WIDDATSL AREA_CHECK scans LINE_KOMOKU regardless of PARASHOW.
    return true;
}

bool sourceEntryTargetMatches(const NewGameSetupState& state, int semanticId,
                              const NewGameSetupTarget& sourceTarget) noexcept {
    switch (state.stage) {
    case NewGameSetupStage::FamilyName:
    case NewGameSetupStage::DaughterName:
        return sourceTarget.kind == NewGameSetupTargetKind::NameButton &&
               sourceTarget.value == semanticId + 1;
    case NewGameSetupStage::GuardianAge:
        if (semanticId == Pc98EntryAgeLayout::confirmSemanticId)
            return sourceTarget.kind == NewGameSetupTargetKind::AgeConfirm;
        return sourceTarget.kind == NewGameSetupTargetKind::AgeDigit &&
               sourceTarget.value == semanticId;
    case NewGameSetupStage::DaughterBirthday:
    case NewGameSetupStage::GuardianBirthday: {
        if (sourceTarget.kind != NewGameSetupTargetKind::Birthday ||
            state.calendarStartMonth < 1 || state.calendarStartMonth > 12)
            return false;
        const int monthOffset =
            (sourceTarget.date.year - state.calendarStartYear) * 12 +
            sourceTarget.date.month - state.calendarStartMonth;
        return monthOffset >= 0 && monthOffset < 12 &&
               semanticId == monthOffset * 32 + sourceTarget.date.day - 1;
    }
    case NewGameSetupStage::BloodType:
        return sourceTarget.kind == NewGameSetupTargetKind::BloodType &&
               sourceTarget.value == semanticId;
    case NewGameSetupStage::Inactive:
    case NewGameSetupStage::Complete:
        return false;
    }
    return false;
}

const Pm2FocusTarget* sourceOrderNeighbor(
    const Pm2UiLayoutSnapshot& snapshot, int semanticId,
    Pm2FocusDirection direction) noexcept {
    const auto* current = find_focus_target(snapshot.focus_targets, semanticId);
    if (current == nullptr) return nullptr;
    const bool forward = direction == Pm2FocusDirection::Down ||
                         direction == Pm2FocusDirection::Right;
    const Pm2FocusTarget* nearest = nullptr;
    const Pm2FocusTarget* wrapped = nullptr;
    for (const auto& candidate : snapshot.focus_targets) {
        if (!candidate.enabled || !candidate.has_pointer_anchor() ||
            candidate.semantic_id == semanticId) {
            continue;
        }
        if (forward) {
            if (candidate.source_order > current->source_order &&
                (nearest == nullptr || candidate.source_order < nearest->source_order))
                nearest = &candidate;
            if (wrapped == nullptr || candidate.source_order < wrapped->source_order)
                wrapped = &candidate;
        } else {
            if (candidate.source_order < current->source_order &&
                (nearest == nullptr || candidate.source_order > nearest->source_order))
                nearest = &candidate;
            if (wrapped == nullptr || candidate.source_order > wrapped->source_order)
                wrapped = &candidate;
        }
    }
    return nearest != nullptr ? nearest : wrapped;
}

bool isWIDMULTPageSelector(const PM2GameStateView& view) noexcept {
    return view.pendingInput == PendingInputKind::Dialog &&
        view.pendingItemSelectorType >= 1 && view.pendingItemSelectorType <= 4 &&
        (view.pendingNative == "ITEMSLCT" || view.pendingNative == "ITEMST");
}

bool isBattleSourceSelector(const PM2GameStateView& view) noexcept {
    return view.pendingInput == PendingInputKind::Dialog &&
        (view.pendingNative == "SLCT" || view.pendingNative == "SLCTX" ||
         view.pendingNative == "WWMUSYA");
}

bool isBattleItemSelector(const PM2GameStateView& view) noexcept {
    return isWIDMULTPageSelector(view);
}

bool stepWIDMULTPage(ShellState& shell, RetailSession& retail,
                          int pageDelta) {
    const auto& view = retail.view();
    if (!isWIDMULTPageSelector(view)) return false;
    const int itemCount = std::clamp(view.pendingOptionCount, 0, 256);
    const int capacity = view.pendingItemSelectorType == 1 ? 12 :
                         view.pendingItemSelectorType == 4 ? 10 : 16;
    const int pageCount = (itemCount + capacity - 1) / capacity;
    if (pageCount <= 1) return false;
    const int currentPage = std::clamp(view.item.page, 0, pageCount - 1);
    const int nextPage = currentPage + pageDelta;
    if (nextPage < 0 || nextPage >= pageCount) return false;
    const int oldBase = currentPage * capacity;
    int row = shell.ui_focus_semantic_id - oldBase;
    const int oldVisible = std::clamp(itemCount - oldBase, 0, capacity);
    if (row < 0 || row >= oldVisible) row = 0;
    // Mouse CHK_EXPCMD keeps the page button highlighted through MUSWAT.
    // Controller/keyboard navigation retains the host spatial-focus policy.
    const bool mousePress = retail.session().hostMouseState().physicalLeftDown;
    if (mousePress) {
        const int button = pageDelta < 0 ? Pc98WIDMULTShopLayout::pageDownSemanticId
                                         : Pc98WIDMULTShopLayout::pageUpSemanticId;
        if (!retail.setItemSelectorFocus(button)) return false;
        shell.ui_focus_semantic_id = button;
    }
    if (!retail.setItemSelectorPageAt(nextPage)) return false;
    if (mousePress) return true;
    const int nextBase = nextPage * capacity;
    const int nextVisible = std::clamp(itemCount - nextBase, 0, capacity);
    if (nextVisible <= 0) return false;
    shell.ui_focus_semantic_id = nextBase + std::clamp(row, 0, nextVisible - 1);
    (void)retail.setItemSelectorFocus(shell.ui_focus_semantic_id);
    return true;
}

int initialRetailFocus(const PM2GameStateView& view,
                       const HostScreenContext& context) {
    if (view.pendingHostWait == PendingHostWaitKind::UserAck) {
        return kNoUiFocusSemanticId;
    }
    const auto details = build_ui_layout_details(
        view, context);
    const auto snapshot = resolve_ui_layout_snapshot(view, context, details);
    if (snapshot.local_input_owner == Pm2LocalInputOwner::Battle) {
        return kNoUiFocusSemanticId;
    }

    // RPGREAD yields repeatedly as VIEWMAP flips pages. ISLCT is not
    // written by WWMUSYA(15); preserve the actual hover (including no hit)
    // rather than resetting keyboard focus from an unrelated script word.
    if (view.pendingInput == PendingInputKind::Dialog &&
        view.pendingNative == "WWMUSYA" && view.sourceSelectorFocusLive) {
        const int focused = view.sourceSelectorFocusedOption;
        if (focused < 0) return kNoUiFocusSemanticId;
        if (const auto* target = find_focus_target(snapshot.focus_targets, focused);
            target != nullptr && target->enabled) return focused;
    }
    if(view.pendingInput==PendingInputKind::SaveLoad)return view.disk.cursorSelection>0?view.disk.cursorSelection:kNoUiFocusSemanticId;
    int preferred = kNoUiFocusSemanticId;
    if (snapshot.local_input_owner == Pm2LocalInputOwner::MainCommand) {
        preferred = view.command.selected;
    } else if (view.pendingInput == PendingInputKind::Dialog ||
               view.pendingInput == PendingInputKind::SaveLoad) {
        // WIDGAMEN starts at color, but after real user input the live
        // selector, not the previous audio ISLCT, owns display focus.
        preferred = view.startupSelector == Pc98StartupSelectorKind::Display
            ? (view.sourceSelectorFocusLive ? view.sourceSelectorFocusedOption : 0)
            : view.pendingNative == "WWMUSYA" ? 0 : view.pendingSelection;
    }
    if (const auto* target = find_focus_target(snapshot.focus_targets, preferred);
        target != nullptr && target->enabled) {
        return preferred;
    }

    const auto first = std::min_element(
        snapshot.focus_targets.begin(), snapshot.focus_targets.end(),
        [](const auto& left, const auto& right) {
            if (left.enabled != right.enabled) return left.enabled;
            return left.source_order < right.source_order;
        });
    if (first != snapshot.focus_targets.end() && first->enabled) {
        if (snapshot.local_input_owner == Pm2LocalInputOwner::ItemSelector &&
            first->semantic_id >= Pc98WIDMULTShopLayout::cancelSemanticId) {
            const auto selectable = std::find_if(
                snapshot.focus_targets.begin(), snapshot.focus_targets.end(),
                [](const auto& candidate) {
                    return candidate.enabled && candidate.has_pointer_anchor() &&
                           candidate.semantic_id <
                               Pc98WIDMULTShopLayout::cancelSemanticId;
                });
            if (selectable != snapshot.focus_targets.end())
                return selectable->semantic_id;
        }
        return first->semantic_id;
    }

    if (view.pendingInput == PendingInputKind::Dialog &&
        view.pendingOptionCount > 0) {
        return std::clamp(view.pendingSelection, 0,
                          view.pendingOptionCount - 1);
    }
    return kNoUiFocusSemanticId;
}


} // namespace

HostScreenOwner host_owner_for_scene(SceneId scene) noexcept {
    switch (scene) {
    case SceneId::MainRoom:
    case SceneId::RetailBoot:
    case SceneId::RetailDialog:
    case SceneId::MushaField:
        return HostScreenOwner::Retail;
    case SceneId::MushaBattle:
        return HostScreenOwner::Battle;
    case SceneId::RetailLoad:
        return HostScreenOwner::Shell;
    case SceneId::Shell:
    case SceneId::Quit:
        return HostScreenOwner::Shell;
    }
    return HostScreenOwner::Shell;
}

SceneId scene_for_host_context(const ShellState& shell,
                               const HostScreenContext& context) noexcept {
    if (context.owner() == HostScreenOwner::Modal) {
        // Modal owns the top-level compositor, while the base scene identity is
        // frozen exactly as it was when the modal opened. The modal renderer
        // composes above this scene; it is not represented by a placeholder.
        return context.baseOwner == HostScreenOwner::Battle
                   ? SceneId::MushaBattle
                   : shell.scene;
    }
    if (context.owner() == HostScreenOwner::Battle) {
        return SceneId::MushaBattle;
    }
    if (context.owner() == HostScreenOwner::Shell) {
        // Fail closed if a stale retail presentation identity survives after
        // the host explicitly returned to the outer shell.
        if (shell.scene == SceneId::RetailBoot ||
            shell.scene == SceneId::RetailDialog ||
            shell.scene == SceneId::MushaField ||
            shell.scene == SceneId::MushaBattle ||
            shell.scene == SceneId::MainRoom || shell.scene == SceneId::RetailLoad) {
            return SceneId::Shell;
        }
    }
    return shell.scene;
}

void sync_shell_to_retail(ShellState& shell, const PM2GameStateView& view,
                          const HostScreenContext& context) {
    // Retail presentation data can outlive the surface that originally showed
    // it. Only the explicit host owner may promote that retained data to the
    // foreground. Modal ownership freezes the base presentation identity.
    if (context.baseOwner == HostScreenOwner::Battle) {
        shell.scene = SceneId::MushaBattle;
        if (context.modal == HostScreenModal::None) {
            // Battle's source ISLCT/ISITM remains authoritative until a host
            // input establishes focus for the current battle selector.
            shell.ui_focus_semantic_id = kNoUiFocusSemanticId;
            return;
        }
    }
    if (context.owner() == HostScreenOwner::Shell) {
        if (shell.scene == SceneId::RetailBoot || shell.scene == SceneId::RetailLoad ||
            shell.scene == SceneId::RetailDialog || shell.scene == SceneId::MushaField ||
            shell.scene == SceneId::MushaBattle ||
            shell.scene == SceneId::MainRoom) {
            shell.scene = SceneId::Shell;
        }
        shell.ui_focus_semantic_id = kNoUiFocusSemanticId;
        return;
    }
    if (context.owner() == HostScreenOwner::Modal) {
        shell.ui_focus_semantic_id = initialRetailFocus(
            view, context);
        return;
    }
    if (!context.ownsRetail()) {
        shell.ui_focus_semantic_id = kNoUiFocusSemanticId;
        return;
    }

    shell.scene = scene_for_retail_view(view);
    shell.ui_focus_semantic_id = initialRetailFocus(
        view, context);
}

bool start_retail_from_title(ShellState& shell, RetailSession& retail,
                             std::uint64_t hostTick) {
    if (!retail.startFromTitleAt(hostTick)) {
        sync_shell_to_retail(shell, retail.view(), retail.screenContext());
        return false;
    }
    sync_shell_to_retail(shell, retail.view(), retail.screenContext());
    return retail.screenContext().ownsRetail() && retail.session().active();
}


bool start_retail_new_game(ShellState& shell, RetailSession& retail) {
    if (!retail.startNewGame()) {
        sync_shell_to_retail(shell, retail.view(), retail.screenContext());
        return false;
    }
    sync_shell_to_retail(shell, retail.view(), retail.screenContext());
    return retail.screenContext().ownsRetail() && retail.session().active();
}

bool start_retail_new_game(ShellState& shell, RetailSession& retail,
                           std::uint64_t hostTick) {
    if (!retail.startNewGameAt(hostTick)) {
        sync_shell_to_retail(shell, retail.view(), retail.screenContext());
        return false;
    }
    sync_shell_to_retail(shell, retail.view(), retail.screenContext());
    return retail.screenContext().ownsRetail() && retail.session().active();
}


bool start_retail_load_game(ShellState& shell, RetailSession& retail) {
    if (!retail.startLoadGame()) {
        sync_shell_to_retail(shell, retail.view(), retail.screenContext());
        return false;
    }
    sync_shell_to_retail(shell, retail.view(), retail.screenContext());
    return retail.session().active();
}

bool start_retail_load_game(ShellState& shell, RetailSession& retail,
                            std::uint64_t hostTick) {
    if (!retail.startLoadGameAt(hostTick)) {
        sync_shell_to_retail(shell, retail.view(), retail.screenContext());
        return false;
    }
    sync_shell_to_retail(shell, retail.view(), retail.screenContext());
    return retail.session().active();
}


bool submit_retail_main_command(ShellState& shell, RetailSession& retail) {
    const auto details = build_ui_layout_details(retail.view(),
                                                 retail.screenContext());
    const auto snapshot = resolve_ui_layout_snapshot(
        retail.view(), retail.screenContext(), details);
    return activate_retail_ui_target(shell, retail, snapshot,
                                     shell.ui_focus_semantic_id);
}

bool submit_retail_main_command(ShellState& shell, RetailSession& retail,
                                std::uint64_t hostTick) {
    const auto details = build_ui_layout_details(retail.view(),
                                                 retail.screenContext());
    const auto snapshot = resolve_ui_layout_snapshot(
        retail.view(), retail.screenContext(), details);
    return activate_retail_ui_target(shell, retail, snapshot,
                                     shell.ui_focus_semantic_id, hostTick);
}

bool submit_retail_dialog(ShellState& shell, RetailSession& retail, int selection) {
    if (selection < 0) {
        const auto ok = retail.submitSelection(selection);
        sync_shell_to_retail(shell, retail.view(), retail.screenContext());
        return ok;
    }
    const auto details = build_ui_layout_details(retail.view(),
                                                 retail.screenContext());
    const auto snapshot = resolve_ui_layout_snapshot(
        retail.view(), retail.screenContext(), details);
    if (snapshot.focus_targets.empty() &&
        retail.screenContext().ownsRetail() &&
        (retail.view().pendingInput == PendingInputKind::Dialog ||
         retail.view().pendingInput == PendingInputKind::SaveLoad) &&
        selection < retail.view().pendingOptionCount) {
        const auto ok = retail.submitSelection(selection);
        sync_shell_to_retail(shell, retail.view(), retail.screenContext());
        return ok;
    }
    return activate_retail_ui_target(shell, retail, snapshot, selection);
}

bool submit_retail_dialog(ShellState& shell, RetailSession& retail, int selection,
                          std::uint64_t hostTick) {
    if (selection < 0) {
        const auto ok = retail.submitSelectionAt(selection, hostTick);
        sync_shell_to_retail(shell, retail.view(), retail.screenContext());
        return ok;
    }
    const auto details = build_ui_layout_details(retail.view(),
                                                 retail.screenContext());
    const auto snapshot = resolve_ui_layout_snapshot(
        retail.view(), retail.screenContext(), details);
    if (snapshot.focus_targets.empty() &&
        retail.screenContext().ownsRetail() &&
        (retail.view().pendingInput == PendingInputKind::Dialog ||
         retail.view().pendingInput == PendingInputKind::SaveLoad) &&
        selection < retail.view().pendingOptionCount) {
        // A source subtype without a Q03/Q04 geometry producer may still be
        // confirmed by its existing keyboard semantic path. It has no pointer
        // target until its owning screen queue registers the source geometry.
        const auto ok = retail.submitSelectionAt(selection, hostTick);
        sync_shell_to_retail(shell, retail.view(), retail.screenContext());
        return ok;
    }
    return activate_retail_ui_target(shell, retail, snapshot, selection,
                                     hostTick);
}

namespace {

bool activateRetailUiTargetImpl(ShellState& shell, RetailSession& retail,
                                const Pm2UiLayoutSnapshot& snapshot,
                                int semanticId,
                                std::optional<std::uint64_t> hostTick) {
    const auto& view = retail.view();
    if (isWIDMULTPageSelector(view) && retail.session().itemPageReleasePending())
        return false;
    const auto& context = retail.screenContext();
    const auto entryStageBefore = view.newGameSetup.stage;
    if (snapshot.layout_generation != context.generation ||
        snapshot.source_step_revision != view.totalSteps) {
        return false;
    }

    const auto details = build_ui_layout_details(
        view, context);
    const int hostSelectedSemanticId =
        snapshot.local_input_owner == Pm2LocalInputOwner::Battle
            ? snapshot.selected_semantic_id : -1;
    const auto current = resolve_ui_layout_snapshot(
        view, context, details, hostSelectedSemanticId);
    if (snapshot.layout_token != current.layout_token ||
        snapshot.surface != current.surface ||
        snapshot.local_input_owner != current.local_input_owner) {
        return false;
    }
    const auto* target = find_focus_target(snapshot.focus_targets, semanticId);
    if (target == nullptr || !target->enabled) return false;
    const auto submitSelection = [&retail, hostTick](int selection) {
        return hostTick ? retail.submitSelectionAt(selection, *hostTick)
                        : retail.submitSelection(selection);
    };

    if (snapshot.local_input_owner == Pm2LocalInputOwner::Selector ||
        snapshot.local_input_owner ==
            Pm2LocalInputOwner::SaveLoadConfirmation ||
        (snapshot.local_input_owner == Pm2LocalInputOwner::Battle &&
         isBattleSourceSelector(retail.view()))) {
        (void)retail.setSourceDialogFocus(semanticId);
    }

    bool submitted = false;
    switch (snapshot.local_input_owner) {
    case Pm2LocalInputOwner::MainCommand:
        if (snapshot.surface != Pm2UiSurface::MainRoom ||
            view.pendingInput != PendingInputKind::MainMenu ||
            !retail.setMainMenuCursor(semanticId)) {
            return false;
        }
        shell.ui_focus_semantic_id = semanticId;
        submitted = submitSelection(semanticId);
        break;
    case Pm2LocalInputOwner::Selector:
        if (!context.ownsRetail() ||
            (view.pendingInput != PendingInputKind::Dialog &&
             view.pendingInput != PendingInputKind::SaveLoad)) {
            return false;
        }
        if (semanticId < 0 || semanticId >= view.pendingOptionCount)
            return false;
        shell.ui_focus_semantic_id = semanticId;
        submitted = submitSelection(semanticId);
        break;
    case Pm2LocalInputOwner::ItemSelector:
        if (!context.ownsRetail() ||
            view.pendingInput != PendingInputKind::Dialog) {
            return false;
        }
        if(view.item.functionEnabled && (semanticId==Pc98WIDMULTShopLayout::removeWeaponSemanticId || semanticId==Pc98WIDMULTShopLayout::removeArmorSemanticId)){
            shell.ui_focus_semantic_id=kNoUiFocusSemanticId;
            submitted=submitSelection(semanticId==Pc98WIDMULTShopLayout::removeWeaponSemanticId?-2:-3);
            break;
        }
        if (isWIDMULTPageSelector(view)) {
            if (semanticId == Pc98WIDMULTShopLayout::pageDownSemanticId)
                return stepWIDMULTPage(shell, retail, -1);
            if (semanticId == Pc98WIDMULTShopLayout::pageUpSemanticId)
                return stepWIDMULTPage(shell, retail, 1);
            if (semanticId == Pc98WIDMULTShopLayout::cancelSemanticId) {
                if (!view.item.cancelEnabled) return false;
                shell.ui_focus_semantic_id = kNoUiFocusSemanticId;
                submitted = submitSelection(-1);
                break;
            }
        }
        if (semanticId < 0 || semanticId >= view.pendingOptionCount)
            return false;
        shell.ui_focus_semantic_id = semanticId;
        submitted = submitSelection(semanticId);
        break;
    case Pm2LocalInputOwner::NewGameEntry: {
        if (snapshot.surface != Pm2UiSurface::Entry ||
            view.pendingInput != PendingInputKind::NewGameSetup ||
            !hostTick.has_value()) {
            return false;
        }
        const int xBytes = target->bounds.center_x() /
                           kPc98GraphBytePixelWidth;
        const auto sourceTarget = hitTestNewGameSetup(
            view.newGameSetup, xBytes, target->bounds.center_y());
        if (!sourceTarget ||
            !sourceEntryTargetMatches(view.newGameSetup, semanticId,
                                      *sourceTarget)) {
            return false;
        }
        shell.ui_focus_semantic_id = semanticId;
        submitted = retail.submitNewGameSetupMouseAt(
            {xBytes, target->bounds.center_y(), false}, *hostTick);
        break;
    }
    case Pm2LocalInputOwner::SaveLoadConfirmation:
        if (view.pendingHostWait != PendingHostWaitKind::UserAck) {
            if (view.pendingInput != PendingInputKind::Dialog &&
                view.pendingInput != PendingInputKind::SaveLoad)
                return false;
            if (view.pendingInput == PendingInputKind::SaveLoad &&
                !diskSlotSelectable(view, semanticId))
                return false;
            shell.ui_focus_semantic_id = semanticId;
            submitted = submitSelection(semanticId);
            break;
        }
        [[fallthrough]];
    case Pm2LocalInputOwner::DialogueAcknowledgement:
        if (view.pendingHostWait != PendingHostWaitKind::UserAck ||
            !retail.acknowledgeUserWait(context.generation))
            return false;
        shell.ui_focus_semantic_id = kNoUiFocusSemanticId;
        submitted = true;
        if (hostTick)
            (void)retail.advanceAt(*hostTick);
        else
            (void)retail.advance();
        break;
    case Pm2LocalInputOwner::Battle:
        if (context.owner() != HostScreenOwner::Battle) {
            return false;
        }
        if (view.pendingHostWait == PendingHostWaitKind::UserAck) {
            if (semanticId != 0 ||
                !retail.acknowledgeUserWait(context.generation)) {
                return false;
            }
            shell.ui_focus_semantic_id = kNoUiFocusSemanticId;
            submitted = true;
            if (hostTick)
                (void)retail.advanceAt(*hostTick);
            else
                (void)retail.advance();
            break;
        }
        if (isBattleItemSelector(view)) {
            if (semanticId == Pc98WIDMULTShopLayout::pageDownSemanticId)
                return stepWIDMULTPage(shell, retail, -1);
            if (semanticId == Pc98WIDMULTShopLayout::pageUpSemanticId)
                return stepWIDMULTPage(shell, retail, 1);
            if (semanticId == Pc98WIDMULTShopLayout::cancelSemanticId ||
                semanticId == Pc98WIDMULTShopLayout::removeWeaponSemanticId ||
                semanticId == Pc98WIDMULTShopLayout::removeArmorSemanticId) {
                const int selection = semanticId == Pc98WIDMULTShopLayout::cancelSemanticId ? -1 :
                    semanticId == Pc98WIDMULTShopLayout::removeWeaponSemanticId ? -2 : -3;
                shell.ui_focus_semantic_id = kNoUiFocusSemanticId;
                submitted = submitSelection(selection);
                break;
            }
        }
        if ((!isBattleSourceSelector(view) &&
             !isBattleItemSelector(view)) ||
            semanticId < 0 || semanticId >= view.pendingOptionCount) {
            return false;
        }
        shell.ui_focus_semantic_id = semanticId;
        submitted = submitSelection(semanticId);
        if (submitted) shell.ui_focus_semantic_id = kNoUiFocusSemanticId;
        break;
    case Pm2LocalInputOwner::MushaField:
    case Pm2LocalInputOwner::None:
        return false;
    }

    if (submitted) {
        sync_shell_to_retail(shell, retail.view(), retail.screenContext());
        if (snapshot.local_input_owner == Pm2LocalInputOwner::NewGameEntry) {
            // WIDNAME returns to its button-selection loop after a character
            // edit. Keep the selected button while this same source stage is
            // active; a stage transition gets the normal initial focus.
            if (retail.view().newGameSetup.stage == entryStageBefore)
                shell.ui_focus_semantic_id = semanticId;
            (void)normalize_retail_ui_focus(shell, retail);
        }
    }
    return submitted;
}

} // namespace

bool activate_retail_ui_target(ShellState& shell, RetailSession& retail,
                               const Pm2UiLayoutSnapshot& snapshot,
                               int semanticId) {
    return activateRetailUiTargetImpl(shell, retail, snapshot, semanticId,
                                      std::nullopt);
}

bool activate_retail_ui_target(ShellState& shell, RetailSession& retail,
                               const Pm2UiLayoutSnapshot& snapshot,
                               int semanticId, std::uint64_t hostTick) {
    return activateRetailUiTargetImpl(shell, retail, snapshot, semanticId,
                                      hostTick);
}

bool activate_retail_ui_target(ShellState& shell, RetailSession& retail,
                               int semanticId, std::uint64_t hostTick) {
    const auto details = build_ui_layout_details(retail.view(),
                                                 retail.screenContext());
    const auto snapshot = resolve_ui_layout_snapshot(
        retail.view(), retail.screenContext(), details);
    return activate_retail_ui_target(shell, retail, snapshot, semanticId,
                                     hostTick);
}

bool activate_retail_ui_target_at(ShellState& shell, RetailSession& retail,
                                  int logicalX, int logicalY,
                                  std::uint64_t hostTick) {
    const auto details = build_ui_layout_details(retail.view(),
                                                 retail.screenContext());
    const auto snapshot = resolve_ui_layout_snapshot(
        retail.view(), retail.screenContext(), details);
    Pm2UiInputRouter router;
    const auto semanticId = router.activatePointer(snapshot, logicalX, logicalY);
    if (!semanticId) return false;
    return activate_retail_ui_target(shell, retail, snapshot, *semanticId,
                                     hostTick);
}

bool route_retail_ui_action(ShellState& shell, RetailSession& retail,
                            ShellAction action, std::uint64_t hostTick) {
    if (retail.sourceSelectorDragging()) return true;
    if (isWIDMULTPageSelector(retail.view()) && retail.session().itemPageReleasePending())
        return true; // consume host actions while the source waits for button release

    const auto& view = retail.view();
    const auto details = build_ui_layout_details(retail.view(),
                                                 retail.screenContext());
    const auto snapshot = resolve_ui_layout_snapshot(
        retail.view(), retail.screenContext(), details);
    std::optional<Pm2FocusDirection> direction;
    switch (action) {
    case ShellAction::Up: direction = Pm2FocusDirection::Up; break;
    case ShellAction::Down: direction = Pm2FocusDirection::Down; break;
    case ShellAction::Left: direction = Pm2FocusDirection::Left; break;
    case ShellAction::Right: direction = Pm2FocusDirection::Right; break;
    default: break;
    }
    switch (snapshot.local_input_owner) {
    case Pm2LocalInputOwner::DialogueAcknowledgement:
        if (action == ShellAction::Confirm || action == ShellAction::Back)
            (void)activate_retail_ui_target(shell, retail, snapshot, 0,
                                            hostTick);
        return true;
    case Pm2LocalInputOwner::MainCommand:
        if (action == ShellAction::Up) {
            (void)move_retail_ui_focus(shell, retail, Pm2FocusDirection::Up);
        } else if (action == ShellAction::Down) {
            (void)move_retail_ui_focus(shell, retail,
                                       Pm2FocusDirection::Down);
        } else if (action == ShellAction::Left) {
            (void)move_retail_ui_focus(shell, retail,
                                       Pm2FocusDirection::Left);
        } else if (action == ShellAction::Right) {
            (void)move_retail_ui_focus(shell, retail,
                                       Pm2FocusDirection::Right);
        } else if (action == ShellAction::Confirm) {
            if (shell.ui_focus_semantic_id == kNoUiFocusSemanticId)
                (void)normalize_retail_ui_focus(shell, retail);
            if (shell.ui_focus_semantic_id != kNoUiFocusSemanticId)
                (void)submit_retail_main_command(shell, retail, hostTick);
        }
        return true;
    case Pm2LocalInputOwner::Selector:
        if (direction) {
            (void)move_retail_ui_focus(shell, retail, *direction);
        } else if (action == ShellAction::Confirm) {
            if (shell.ui_focus_semantic_id == kNoUiFocusSemanticId)
                (void)normalize_retail_ui_focus(shell, retail);
            if (shell.ui_focus_semantic_id != kNoUiFocusSemanticId)
                (void)submit_retail_dialog(shell, retail,
                                           shell.ui_focus_semantic_id, hostTick);
        } else if (action == ShellAction::Back) {
            if (view.pendingNative == "SLCTX") return true;
            // KAIMONO purchase confirmation distinguishes right-click (-1)
            // from the explicit third option (2, leave shop).
            (void)submit_retail_dialog(shell, retail, -1, hostTick);
        }
        return true;
    case Pm2LocalInputOwner::SaveLoadConfirmation:
        if (view.pendingHostWait == PendingHostWaitKind::UserAck) {
            if (action == ShellAction::Confirm || action == ShellAction::Back)
                (void)activate_retail_ui_target(shell, retail, snapshot, 0, hostTick);
            return true;
        }
        if (direction) {
            auto move = *direction;
            if (view.pendingInput == PendingInputKind::Dialog) {
                if (move == Pm2FocusDirection::Left) move = Pm2FocusDirection::Up;
                if (move == Pm2FocusDirection::Right) move = Pm2FocusDirection::Down;
            }
            (void)move_retail_ui_focus(shell, retail, move);
        } else if (action == ShellAction::Confirm &&
                   (view.pendingInput == PendingInputKind::Dialog ||
                    view.pendingInput == PendingInputKind::SaveLoad)) {
            if (shell.ui_focus_semantic_id == kNoUiFocusSemanticId)
                if (view.pendingInput == PendingInputKind::SaveLoad)
                    (void)move_retail_ui_focus(
                        shell, retail, Pm2FocusDirection::Down);
                else
                    (void)normalize_retail_ui_focus(shell, retail);
            if (shell.ui_focus_semantic_id != kNoUiFocusSemanticId) {
                (void)activate_retail_ui_target(
                    shell, retail, snapshot, shell.ui_focus_semantic_id,
                    hostTick);
            }
        } else if (action == ShellAction::Back &&
                   (view.pendingInput == PendingInputKind::Dialog ||
                    view.pendingInput == PendingInputKind::SaveLoad)) {
            if (view.pendingNative == "SLCTX") return true;
            // native_main maps the physical right mouse button to Back. The
            // original WIDDTSLC path returns AX=-1 for that button; it is
            // distinct from activating the visible slot 11 cancel row.
            shell.ui_focus_semantic_id = kNoUiFocusSemanticId;
            (void)retail.submitSelectionAt(-1, hostTick);
            sync_shell_to_retail(shell, retail.view(),
                                 retail.screenContext());
        }
        return true;
    case Pm2LocalInputOwner::ItemSelector:
        if (action == ShellAction::PageUp ||
            action == ShellAction::PageDown) {
            if (isWIDMULTPageSelector(view)) {
                (void)stepWIDMULTPage(
                    shell, retail,
                    action == ShellAction::PageUp ? 1 : -1);
            }
        } else if (direction) {
            (void)move_retail_ui_focus(shell, retail, *direction);
        } else if (action == ShellAction::Confirm) {
            if (shell.ui_focus_semantic_id == kNoUiFocusSemanticId)
                (void)normalize_retail_ui_focus(shell, retail);
            if (shell.ui_focus_semantic_id != kNoUiFocusSemanticId)
                (void)submit_retail_dialog(shell, retail,
                                           shell.ui_focus_semantic_id, hostTick);
        } else if (action == ShellAction::Back) {
            // WIDMAIN_3 tests the right button unconditionally. FLAG_CANCEL_EN
            // governs the separate visible cancel control, not right-click.
            (void)submit_retail_dialog(shell, retail, -1, hostTick);
        }
        return true;
    case Pm2LocalInputOwner::Battle:
        if (retail.screenContext().owner() != HostScreenOwner::Battle)
            return true;
        if (view.pendingHostWait == PendingHostWaitKind::UserAck) {
            if (action == ShellAction::Confirm || action == ShellAction::Back)
                (void)activate_retail_ui_target(
                    shell, retail, snapshot, 0, hostTick);
            return true;
        }
        if (!isBattleSourceSelector(view) && !isBattleItemSelector(view))
            return false;
        if (snapshot.focus_targets.empty()) return false;
        if (isBattleItemSelector(view)) {
            if (action == ShellAction::PageUp || action == ShellAction::PageDown) {
                (void)stepWIDMULTPage(shell, retail, action == ShellAction::PageUp ? 1 : -1);
            } else if (direction) {
                (void)move_retail_ui_focus(shell, retail, *direction);
            } else if (action == ShellAction::Confirm) {
                if (shell.ui_focus_semantic_id == kNoUiFocusSemanticId)
                    (void)normalize_retail_ui_focus(shell, retail);
                (void)activate_retail_ui_target(shell, retail, snapshot, shell.ui_focus_semantic_id, hostTick);
            } else if (action == ShellAction::Back) {
                (void)retail.submitSelectionAt(-1, hostTick);
                sync_shell_to_retail(shell, retail.view(), retail.screenContext());
            }
            return true;
        }
        if (view.pendingOptionCount <= 0) return true;
        if (shell.ui_focus_semantic_id == kNoUiFocusSemanticId) {
            shell.ui_focus_semantic_id = std::clamp(
                view.pendingSelection, 0, view.pendingOptionCount - 1);
        } else {
            shell.ui_focus_semantic_id = std::clamp(
                shell.ui_focus_semantic_id, 0,
                view.pendingOptionCount - 1);
        }
        if (action == ShellAction::Up || action == ShellAction::Left) {
            (void)move_retail_ui_focus(shell, retail, Pm2FocusDirection::Up);
        } else if (action == ShellAction::Down ||
                   action == ShellAction::Right) {
            (void)move_retail_ui_focus(shell, retail,
                                       Pm2FocusDirection::Down);
        } else if (action == ShellAction::Confirm) {
            (void)activate_retail_ui_target(
                shell, retail, snapshot, shell.ui_focus_semantic_id,
                hostTick);
        } else if (action == ShellAction::Back) {
            shell.ui_focus_semantic_id = kNoUiFocusSemanticId;
            (void)retail.submitSelectionAt(-1, hostTick);
            sync_shell_to_retail(shell, retail.view(),
                                 retail.screenContext());
        }
        return true;
    case Pm2LocalInputOwner::NewGameEntry:
        if (action == ShellAction::Back) {
            (void)retail.submitNewGameSetupMouseAt({0, 0, true}, hostTick);
            sync_shell_to_retail(shell, retail.view(),
                                 retail.screenContext());
        } else if (action == ShellAction::Confirm) {
            (void)activate_retail_ui_target(
                shell, retail, shell.ui_focus_semantic_id, hostTick);
        } else if (action == ShellAction::Up || action == ShellAction::Down ||
                   action == ShellAction::Left || action == ShellAction::Right) {
            Pm2FocusDirection direction = Pm2FocusDirection::Down;
            if (action == ShellAction::Up) direction = Pm2FocusDirection::Up;
            else if (action == ShellAction::Left)
                direction = Pm2FocusDirection::Left;
            else if (action == ShellAction::Right)
                direction = Pm2FocusDirection::Right;
            (void)move_retail_ui_focus(shell, retail, direction);
        }
        return true;
    default:
        if (!retail.screenContext().ownsRetail()) return false;
        switch (retail.progress().kind) {
        case RetailProgressKind::UserAcknowledgement:
            if (action == ShellAction::Confirm || action == ShellAction::Back) {
                if (retail.acknowledgeUserWait(
                        retail.screenContext().generation)) {
                    (void)retail.advanceAt(hostTick);
                    sync_shell_to_retail(shell, retail.view(),
                                         retail.screenContext());
                }
            }
            return true;
        case RetailProgressKind::TimedWait:
        case RetailProgressKind::KeyboardWait:
        case RetailProgressKind::MouseButtonWait:
        case RetailProgressKind::MushaFieldEffect:
        case RetailProgressKind::BudgetContinuation:
        case RetailProgressKind::Fault:
        case RetailProgressKind::UnclassifiedYield:
            // Retail owns the source at this boundary. No source cancel/skip
            // target exists, so keep input with the active source routine.
            return true;
        case RetailProgressKind::Choice:
        case RetailProgressKind::MushaFieldInput:
        case RetailProgressKind::Finished:
            return false;
        }
        return false;
    }
}

namespace {
// WIDMAIN checks four independent regions, not a single generic UI hit.
// Keep page-end controls mouse-active: PAGE_UP/DOWN itself rejects movement.
struct WIDMULTPointerHits {
    int card=-1, page=-1, function=-1, cancel=-1;
    int primary() const noexcept {
        return page!=-1?page:function!=-1?function:card!=-1?card:cancel;
    }
};
WIDMULTPointerHits widmultPointerHits(const Pm2UiLayoutSnapshot& snapshot,int x,int y) {
    using L=Pc98WIDMULTShopLayout;
    WIDMULTPointerHits hit;
    int cardOrder=0x7fffffff, pageOrder=0x7fffffff, functionOrder=0x7fffffff;
    for(const auto& target:snapshot.focus_targets){
        if(!target.bounds.contains(x,y))continue;
        const int id=target.semantic_id;
        if(id==L::pageDownSemanticId||id==L::pageUpSemanticId){
            if(target.source_order<pageOrder){hit.page=id;pageOrder=target.source_order;}
        }else if(target.enabled && (id==L::removeWeaponSemanticId||id==L::removeArmorSemanticId)){
            if(target.source_order<functionOrder){hit.function=id;functionOrder=target.source_order;}
        }else if(target.enabled && id==L::cancelSemanticId){hit.cancel=id;}
        else if(target.enabled && id>=0 && id<L::pageDownSemanticId && target.source_order<cardOrder){
            hit.card=id;cardOrder=target.source_order;
        }
    }
    if(hit.card!=-1)hit.cancel=-1; // LOC_CANCEL_ERASE
    return hit;
}
bool updateWIDMULTPointer(ShellState& shell,RetailSession& retail,const WIDMULTPointerHits& hit){
    if(!retail.setItemSelectorPointerFocus(hit.card,hit.page,hit.function,hit.cancel))return false;
    shell.ui_focus_semantic_id=hit.primary();
    return true;
}
} // namespace

bool route_retail_ui_pointer_at(ShellState& shell, RetailSession& retail,
                                int logicalX, int logicalY,
                                std::uint64_t hostTick) {
    if (retail.sourceSelectorDragging() &&
        retail.handleSourceSelectorDrag(logicalX, logicalY, true, hostTick)) {
        shell.ui_focus_semantic_id = kNoUiFocusSemanticId;
        return true;
    }
    if (isWIDMULTPageSelector(retail.view()) && retail.session().itemPageReleasePending())
        return true; // consume host actions while the source waits for button release

    const auto details = build_ui_layout_details(retail.view(),
                                                 retail.screenContext());
    const auto snapshot = resolve_ui_layout_snapshot(
        retail.view(), retail.screenContext(), details);
    if (isWIDMULTPageSelector(retail.view()) &&
        (snapshot.local_input_owner==Pm2LocalInputOwner::ItemSelector || snapshot.local_input_owner==Pm2LocalInputOwner::Battle)) {
        using L=Pc98WIDMULTShopLayout;
        const auto hit=widmultPointerHits(snapshot,logicalX,logicalY);
        if(!updateWIDMULTPointer(shell,retail,hit))return true;
        const auto& mouse=retail.session().hostMouseState();
        const bool right=mouse.physicalRightDown;
        const bool left=mouse.physicalLeftDown||!right; // touch / semantic pointer activation
        if(left && hit.page!=-1){
            const auto& view=retail.view();
            const int cap=view.pendingItemSelectorType==1?12:view.pendingItemSelectorType==4?10:16;
            const int last=std::max(0,(view.pendingOptionCount-1)/cap);
            const int delta=hit.page==L::pageDownSemanticId?-1:1;
            (void)retail.setItemSelectorPageAt(std::clamp(view.item.page+delta,0,last));
            return true;
        }
        std::optional<int> selection;
        if(left && hit.function!=-1)selection=hit.function==L::removeWeaponSemanticId?-2:-3;
        else if(hit.cancel!=-1 && (left||right))selection=-1;
        else if(left && hit.card!=-1)selection=hit.card;
        else if(right)selection=-1;
        if(selection){
            (void)retail.submitSelectionAt(*selection,hostTick);
            sync_shell_to_retail(shell,retail.view(),retail.screenContext());
        }
        return true;
    }
    // WIDSLCT WINDOW_SELECT and WIDRPGSLCT sample the right button
    // before considering the left button or row hit. SLCTX disables only
    // right cancellation, not left selection. Do not apply WIDMULT priority.
    const auto& view = retail.view();
    if (view.pendingInput == PendingInputKind::Dialog &&
        (view.pendingNative == "SLCT" || view.pendingNative == "SLCTX" ||
         view.pendingNative == "WWMUSYA") &&
        (snapshot.local_input_owner == Pm2LocalInputOwner::Selector ||
         snapshot.local_input_owner == Pm2LocalInputOwner::Battle ||
         snapshot.local_input_owner == Pm2LocalInputOwner::SaveLoadConfirmation)) {
        const auto& mouse = retail.session().hostMouseState();
        if (mouse.physicalRightDown) {
            const bool cancelDisabled = view.pendingNative == "SLCTX" ||
                retail.session().runtime().variable("FLAG_LEFT_BOTTON_DISABLE") != 0;
            if (!cancelDisabled) {
                (void)retail.submitSelectionAt(-1, hostTick);
                sync_shell_to_retail(shell, retail.view(), retail.screenContext());
                return true;
            }
            if (!mouse.physicalLeftDown) {
                // A disabled right button still permits the source row scan.
                (void)focus_retail_ui_pointer_at(shell, retail, logicalX, logicalY);
                return true;
            }
        }
        if (retail.handleSourceSelectorDrag(logicalX, logicalY, true, hostTick)) {
            shell.ui_focus_semantic_id = kNoUiFocusSemanticId;
            return true;
        }
    }
    // WIDDATSL DTSLC_MAIN scans and draws the cursor before checking
    // buttons; left wins even on a no-hit (which continues the loop).
    if (view.pendingInput == PendingInputKind::SaveLoad &&
        snapshot.local_input_owner == Pm2LocalInputOwner::SaveLoadConfirmation) {
        const auto& mouse = retail.session().hostMouseState();
        const int hit = Pc98SaveLoadLayout::hitTest(logicalX, logicalY,
                                                    view.disk.sideMenuLines);
        (void)retail.setDiskSelectorFocus(hit);
        shell.ui_focus_semantic_id = hit;
        const bool left = mouse.physicalLeftDown || !mouse.physicalRightDown;
        if (left && hit != -1) {
            (void)activate_retail_ui_target(shell, retail, snapshot, hit, hostTick);
        } else if (!left && mouse.physicalRightDown) {
            (void)retail.submitSelectionAt(-1, hostTick);
            sync_shell_to_retail(shell, retail.view(), retail.screenContext());
        }
        return true;
    }
    // WIDCMND CMND_MAIN tests left first. Right-only input never
    // completes the command picker, but AREA_CHECK/CURSOLE_PUT still run.
    if (snapshot.local_input_owner == Pm2LocalInputOwner::MainCommand) {
        const auto& mouse = retail.session().hostMouseState();
        if (mouse.physicalRightDown && !mouse.physicalLeftDown) {
            (void)focus_retail_ui_pointer_at(shell, retail, logicalX, logicalY);
            return true;
        }
    }
    switch (snapshot.local_input_owner) {
    case Pm2LocalInputOwner::MainCommand:
    case Pm2LocalInputOwner::Selector:
    case Pm2LocalInputOwner::ItemSelector:
    case Pm2LocalInputOwner::SaveLoadConfirmation:
    case Pm2LocalInputOwner::DialogueAcknowledgement:
    case Pm2LocalInputOwner::Battle:
    case Pm2LocalInputOwner::NewGameEntry: {
        Pm2UiInputRouter router;
        const auto semanticId = router.activatePointer(snapshot, logicalX,
                                                       logicalY);
        if (semanticId) {
            (void)activate_retail_ui_target(shell, retail, snapshot,
                                            *semanticId, hostTick);
        } else {
            // A click on empty space also clears a stale hover, even when no
            // preceding mouse-motion event was delivered by the host.
            (void)focus_retail_ui_pointer_at(shell, retail, logicalX, logicalY);
        }
        // The top owner consumes the event even when it hits no target.
        return true;
    }
    case Pm2LocalInputOwner::MushaField: {
        // Original WIDDIRSL mouse selection has byte-X / scanline-Y hit
        // rectangles independent of the FXYAJI visible image headers.
        // Feed the exact same WWMUSYA(3) input bridge as keyboard actions.
        // Do not advance time or inject an empty input for a blank click.
        if (retail.screenContext().owner() != HostScreenOwner::MushaField ||
            retail.view().pendingInput != PendingInputKind::MushaField)
            return false;
        const int button = Pc98MushaDirectionLayout::hitTestPixel(logicalX, logicalY);
        if (button != 0) {
            MushaInputFrame input{};
            switch (button) {
            case 1: input.up = true; break;
            case 2: input.down = true; break;
            case 3: input.left = true; break;
            case 4: input.right = true; break;
            case 5: input.back = true; break; // source camp button
            default: break;
            }
            (void)retail.submitMushaInputAt(
                input, retail.screenContext().generation, hostTick);
            sync_shell_to_retail(shell, retail.view(), retail.screenContext());
        }
        return true; // field owns blank clicks, but they change no state
    }
    case Pm2LocalInputOwner::None:
        return false;
    }
    return false;
}

bool focus_retail_ui_pointer_at(ShellState& shell, RetailSession& retail,
                                int logicalX, int logicalY,
                                std::uint64_t hostTick) {
    if (retail.handleSourceSelectorDrag(logicalX, logicalY, false, hostTick)) {
        shell.ui_focus_semantic_id = kNoUiFocusSemanticId;
        return true;
    }
    if (isWIDMULTPageSelector(retail.view()) && retail.session().itemPageReleasePending())
        return true; // consume host actions while the source waits for button release

    const auto& context = retail.screenContext();
    const bool ownsSaveLoadModal =
        context.owner() == HostScreenOwner::Modal &&
        context.modal == HostScreenModal::SaveLoad;
    const bool ownsBattle = context.owner() == HostScreenOwner::Battle;
    if (!context.ownsRetail() && !ownsSaveLoadModal && !ownsBattle)
        return false;
    const auto details = build_ui_layout_details(retail.view(),
                                                 retail.screenContext());
    const auto snapshot = resolve_ui_layout_snapshot(
        retail.view(), retail.screenContext(), details);
    if (snapshot.local_input_owner != Pm2LocalInputOwner::MainCommand &&
        snapshot.local_input_owner != Pm2LocalInputOwner::NewGameEntry &&
        snapshot.local_input_owner != Pm2LocalInputOwner::Selector &&
        snapshot.local_input_owner != Pm2LocalInputOwner::ItemSelector &&
        snapshot.local_input_owner != Pm2LocalInputOwner::Battle &&
        snapshot.local_input_owner !=
            Pm2LocalInputOwner::SaveLoadConfirmation) {
        return false;
    }

    if(isWIDMULTPageSelector(retail.view()) &&
       (snapshot.local_input_owner==Pm2LocalInputOwner::ItemSelector||snapshot.local_input_owner==Pm2LocalInputOwner::Battle)){
        (void)updateWIDMULTPointer(shell,retail,widmultPointerHits(snapshot,logicalX,logicalY));
        return true;
    }
    Pm2UiInputRouter router;
    if (!router.focusPointer(snapshot, logicalX, logicalY)) {
        if (snapshot.local_input_owner == Pm2LocalInputOwner::MainCommand) {
            (void)retail.setMainMenuCursor(-1);
            shell.ui_focus_semantic_id = kNoUiFocusSemanticId;
        } else if (snapshot.local_input_owner == Pm2LocalInputOwner::Selector ||
                   (snapshot.local_input_owner == Pm2LocalInputOwner::Battle &&
                    isBattleSourceSelector(retail.view()))) {
            (void)retail.setSourceDialogFocus(-1);
            shell.ui_focus_semantic_id = kNoUiFocusSemanticId;
        }
        else if (snapshot.local_input_owner ==
                 Pm2LocalInputOwner::SaveLoadConfirmation) {
            if (retail.view().pendingInput == PendingInputKind::SaveLoad)
                (void)retail.setDiskSelectorFocus(-1);
            else if (retail.view().pendingInput == PendingInputKind::Dialog)
                (void)retail.setSourceDialogFocus(-1);
            shell.ui_focus_semantic_id = kNoUiFocusSemanticId;
        }
        else if(snapshot.local_input_owner==Pm2LocalInputOwner::ItemSelector ||
                (snapshot.local_input_owner==Pm2LocalInputOwner::Battle && isBattleItemSelector(retail.view()))){
            (void)retail.setItemSelectorFocus(-1);shell.ui_focus_semantic_id=kNoUiFocusSemanticId;
        } else if (snapshot.local_input_owner == Pm2LocalInputOwner::NewGameEntry)
            // WIDBORTH clears SHOW_DATESET and restores its saved day when the
            // pointer no longer hits a valid calendar date. Clearing entry
            // focus also removes its renderer's selected-date summary.
            shell.ui_focus_semantic_id = kNoUiFocusSemanticId;
        return true;
    }
    if (snapshot.local_input_owner == Pm2LocalInputOwner::Battle &&
        retail.view().pendingHostWait == PendingHostWaitKind::UserAck) {
        // A full-screen acknowledgement target is not a selector focus.
        // Leave the previous source selection untouched; successful ack
        // activation clears the cursor before another selector can appear.
        return true;
    }
    const int semanticId = router.focusedSemanticId();
    if (snapshot.local_input_owner == Pm2LocalInputOwner::Selector ||
        snapshot.local_input_owner ==
            Pm2LocalInputOwner::SaveLoadConfirmation ||
        (snapshot.local_input_owner == Pm2LocalInputOwner::Battle &&
         isBattleSourceSelector(retail.view()))) {
        (void)retail.setSourceDialogFocus(semanticId);
    }
    if (snapshot.local_input_owner == Pm2LocalInputOwner::MainCommand) {
        if (!retail.setMainMenuCursor(semanticId)) return false;
        shell.ui_focus_semantic_id = semanticId;
    } else {
        if(snapshot.local_input_owner==Pm2LocalInputOwner::ItemSelector ||
           (snapshot.local_input_owner==Pm2LocalInputOwner::Battle && isBattleItemSelector(retail.view())))
            (void)retail.setItemSelectorFocus(semanticId);
        if(snapshot.local_input_owner==Pm2LocalInputOwner::SaveLoadConfirmation)(void)retail.setDiskSelectorFocus(semanticId);
        shell.ui_focus_semantic_id = semanticId;
    }
    return true;
}

bool move_retail_ui_focus(ShellState& shell, RetailSession& retail,
                          Pm2FocusDirection direction) {
    if (isWIDMULTPageSelector(retail.view()) && retail.session().itemPageReleasePending())
        return true; // consume host actions while the source waits for button release

    const auto details = build_ui_layout_details(retail.view(),
                                                 retail.screenContext());
    const auto snapshot = resolve_ui_layout_snapshot(
        retail.view(), retail.screenContext(), details);
    Pm2UiInputRouter router;
    int current = shell.ui_focus_semantic_id;
    switch (snapshot.local_input_owner) {
    case Pm2LocalInputOwner::Selector:
    case Pm2LocalInputOwner::ItemSelector:
    case Pm2LocalInputOwner::Battle:
    case Pm2LocalInputOwner::SaveLoadConfirmation:
    case Pm2LocalInputOwner::MainCommand:
    case Pm2LocalInputOwner::NewGameEntry:
        break;
    default:
        return false;
    }

    if (snapshot.focus_targets.empty() &&
        retail.view().pendingInput == PendingInputKind::Dialog &&
        (snapshot.local_input_owner == Pm2LocalInputOwner::Selector ||
         snapshot.local_input_owner == Pm2LocalInputOwner::ItemSelector ||
         snapshot.local_input_owner ==
             Pm2LocalInputOwner::SaveLoadConfirmation)) {
        // Preserve the existing keyboard selector path when a source subtype
        // has no registered geometry yet. Pointer activation still fails
        // closed because it has no source-backed target.
        const int count = std::max(1, retail.view().pendingOptionCount);
        const int selected = current == kNoUiFocusSemanticId
            ? std::clamp(retail.view().pendingSelection, 0, count - 1)
            : std::clamp(current, 0, count - 1);
        const int delta = direction == Pm2FocusDirection::Up ||
                                  direction == Pm2FocusDirection::Left
            ? -1 : 1;
        shell.ui_focus_semantic_id =
            (selected + delta + count) % count;
        (void)retail.setSourceDialogFocus(shell.ui_focus_semantic_id);
        return true;
    }

    if (current == kNoUiFocusSemanticId &&
        snapshot.local_input_owner == Pm2LocalInputOwner::Battle && !isBattleItemSelector(retail.view())) {
        current = std::clamp(
            retail.view().pendingSelection, 0,
            std::max(1, retail.view().pendingOptionCount) - 1);
    }
    if (current == kNoUiFocusSemanticId) {
        const auto first = std::min_element(
            snapshot.focus_targets.begin(), snapshot.focus_targets.end(),
            [](const auto& left, const auto& right) {
                if (left.enabled != right.enabled) return left.enabled;
                return left.source_order < right.source_order;
            });
        if (first == snapshot.focus_targets.end() || !first->enabled)
            return false;
        current = first->semantic_id;
        if (retail.view().pendingInput == PendingInputKind::SaveLoad &&
            direction != Pm2FocusDirection::Right) {
            shell.ui_focus_semantic_id = current;
            return retail.setDiskSelectorFocus(current);
        }
    }
    (void)router.focusTarget(snapshot, current);
    if (!router.moveFocus(snapshot, direction)) {
        // Equipment only: PM2WIN keeps the current card when a direction
        // has no candidate. Preserve the existing spatial routing everywhere
        // else; prevent the source-order fallback at the two right-column
        // ends (WID1LOC slots 11 and 7, independent of inventory page).
        if (snapshot.local_input_owner == Pm2LocalInputOwner::ItemSelector &&
            retail.view().pendingItemSelectorType == 1 &&
            retail.view().item.functionEnabled) {
            const auto* card = find_focus_target(snapshot.focus_targets, current);
            if (card && ((card->source_order == 11 && direction == Pm2FocusDirection::Up) ||
                         (card->source_order == 7 && direction == Pm2FocusDirection::Down))) {
                if (!retail.setItemSelectorFocus(current)) return false;
                shell.ui_focus_semantic_id = current;
                return true;
            }
        }

        const bool horizontal = direction == Pm2FocusDirection::Left ||
                                direction == Pm2FocusDirection::Right;
        if (snapshot.local_input_owner == Pm2LocalInputOwner::NewGameEntry ||
            (horizontal && (snapshot.local_input_owner == Pm2LocalInputOwner::ItemSelector ||
                            snapshot.local_input_owner == Pm2LocalInputOwner::SaveLoadConfirmation ||
                            snapshot.local_input_owner == Pm2LocalInputOwner::Selector)))
            return false;
        const auto* fallback = sourceOrderNeighbor(snapshot, current, direction);
        if (fallback == nullptr ||
            !router.focusTarget(snapshot, fallback->semantic_id)) {
            return false;
        }
    }
    const int next = router.focusedSemanticId();
    switch (snapshot.local_input_owner) {
    case Pm2LocalInputOwner::MainCommand:
        if (!retail.setMainMenuCursor(next)) return false;
        shell.ui_focus_semantic_id = next;
        break;
    case Pm2LocalInputOwner::ItemSelector:
        (void)retail.setItemSelectorFocus(next);
        shell.ui_focus_semantic_id=next;
        break;
    case Pm2LocalInputOwner::Selector:
    case Pm2LocalInputOwner::Battle:
        if (isBattleItemSelector(retail.view())) (void)retail.setItemSelectorFocus(next);
        shell.ui_focus_semantic_id = next;
        break;
    case Pm2LocalInputOwner::SaveLoadConfirmation:
        (void)retail.setDiskSelectorFocus(next);
        shell.ui_focus_semantic_id = next;
        break;
    case Pm2LocalInputOwner::NewGameEntry:
        shell.ui_focus_semantic_id = next;
        break;
    default:
        return false;
    }
    if (snapshot.local_input_owner != Pm2LocalInputOwner::ItemSelector && !isBattleItemSelector(retail.view()))
        (void)retail.setSourceDialogFocus(next);
    return true;
}

bool normalize_retail_ui_focus(ShellState& shell, RetailSession& retail) {
    if (retail.sourceSelectorDragging()) return true;
    if (isWIDMULTPageSelector(retail.view()) && retail.session().itemPageReleasePending())
        return true; // consume host actions while the source waits for button release

    // Frame normalization must not collapse independent source pointer hovers.
    if(isWIDMULTPageSelector(retail.view()) && retail.session().runtime().variable("PM2_WIDMULT_POINTER_MODE")) {
        using L=Pc98WIDMULTShopLayout;
        const int focus=retail.session().runtime().variable("PM2_WIDMULT_FOCUS");
        const int type=retail.view().pendingItemSelectorType;
        const int cap=type==1?12:type==4?10:16;
        shell.ui_focus_semantic_id=focus>=0?retail.view().item.page*cap+focus:
            focus==-11?L::pageDownSemanticId:focus==-12?L::pageUpSemanticId:
            focus==-13?L::removeWeaponSemanticId:focus==-14?L::removeArmorSemanticId:
            focus==-10?L::cancelSemanticId:kNoUiFocusSemanticId;
        return true;
    }
    if(retail.view().pendingInput==PendingInputKind::SaveLoad)return true; // preserve source no-hit state
    const auto details = build_ui_layout_details(retail.view(),
                                                 retail.screenContext());
    const auto snapshot = resolve_ui_layout_snapshot(
        retail.view(), retail.screenContext(), details);
    switch (snapshot.local_input_owner) {
    case Pm2LocalInputOwner::MainCommand:
    case Pm2LocalInputOwner::Selector:
    case Pm2LocalInputOwner::ItemSelector:
    case Pm2LocalInputOwner::SaveLoadConfirmation:
    case Pm2LocalInputOwner::NewGameEntry:
        break;
    case Pm2LocalInputOwner::Battle:
        if (shell.ui_focus_semantic_id == kNoUiFocusSemanticId && !isBattleItemSelector(retail.view())) return true;
        break;
    default:
        return false;
    }
    if (const auto* current = find_focus_target(
            snapshot.focus_targets, shell.ui_focus_semantic_id);
        current != nullptr && current->enabled) {
        if (snapshot.local_input_owner == Pm2LocalInputOwner::ItemSelector || isBattleItemSelector(retail.view()))
            return retail.setItemSelectorFocus(shell.ui_focus_semantic_id);
        if (snapshot.local_input_owner == Pm2LocalInputOwner::MainCommand)
            return retail.setMainMenuCursor(shell.ui_focus_semantic_id);
        (void)retail.setSourceDialogFocus(shell.ui_focus_semantic_id);
        return true;
    }
    const auto first = std::min_element(
        snapshot.focus_targets.begin(), snapshot.focus_targets.end(),
        [](const auto& left, const auto& right) {
            if (left.enabled != right.enabled) return left.enabled;
            return left.source_order < right.source_order;
        });
    if (first == snapshot.focus_targets.end() || !first->enabled) {
        shell.ui_focus_semantic_id = kNoUiFocusSemanticId;
        (void)retail.setSourceDialogFocus(-1);
        return false;
    }
    shell.ui_focus_semantic_id = first->semantic_id;
    if (snapshot.local_input_owner == Pm2LocalInputOwner::MainCommand)
        return retail.setMainMenuCursor(first->semantic_id);
    if (snapshot.local_input_owner == Pm2LocalInputOwner::ItemSelector || isBattleItemSelector(retail.view()))
        return retail.setItemSelectorFocus(first->semantic_id);
    (void)retail.setSourceDialogFocus(first->semantic_id);
    return true;
}

bool submit_retail_battle_action(ShellState& shell, RetailSession& retail,
                                 ShellAction action, std::uint64_t hostTick) {
    const auto& context = retail.screenContext();
    if (context.owner() != HostScreenOwner::Battle) return false;
    if (route_retail_ui_action(shell, retail, action, hostTick)) return true;

    const auto& view = retail.view();
    if (view.pendingInput != PendingInputKind::Dialog ||
        view.pendingOptionCount <= 0) {
        return true;
    }

    const int count = view.pendingOptionCount;
    if (shell.ui_focus_semantic_id == kNoUiFocusSemanticId) {
        shell.ui_focus_semantic_id =
            std::clamp(view.pendingSelection, 0, count - 1);
    } else {
        shell.ui_focus_semantic_id =
            std::clamp(shell.ui_focus_semantic_id, 0, count - 1);
    }

    if (action == ShellAction::Up || action == ShellAction::Left) {
        shell.ui_focus_semantic_id =
            (shell.ui_focus_semantic_id - 1 + count) % count;
        return true;
    }
    if (action == ShellAction::Down || action == ShellAction::Right) {
        shell.ui_focus_semantic_id =
            (shell.ui_focus_semantic_id + 1) % count;
        return true;
    }
    if (action == ShellAction::Confirm) {
        const auto selection = shell.ui_focus_semantic_id;
        shell.ui_focus_semantic_id = kNoUiFocusSemanticId;
        (void)retail.submitSelectionAt(selection, hostTick);
        sync_shell_to_retail(shell, retail.view(), retail.screenContext());
        return true;
    }
    if (action == ShellAction::Back && view.pendingNative == "ITEMSLCT") {
        // RPGMEN.TXT explicitly handles ISITM=-1 as “no item” and returns to
        // ATTAKE_GIRL. SLCTX has no corresponding cancel branch; passing -1
        // there would fall through the source turn and hand control to the
        // enemy. Keep that source menu open instead of inventing a result.
        shell.ui_focus_semantic_id = kNoUiFocusSemanticId;
        (void)retail.submitSelectionAt(-1, hostTick);
        sync_shell_to_retail(shell, retail.view(), retail.screenContext());
        return true;
    }

    // Battle owns all physical actions while its source call is active. A
    // source menu without a cancel result consumes Back without advancing.
    return true;
}

bool dismiss_empty_battle_modal_on_back(RetailSession& retail,
                                        ShellAction action) noexcept {
    const auto& context = retail.screenContext();
    if (action != ShellAction::Back ||
        context.owner() != HostScreenOwner::Modal ||
        context.baseOwner != HostScreenOwner::Battle ||
        context.modal != HostScreenModal::SaveLoad ||
        retail.view().disk.open) {
        return false;
    }
    retail.closeModal();
    return true;
}

bool submit_retail_musha_action(ShellState& shell, RetailSession& retail,
                                ShellAction action, std::uint64_t hostTick) {
    if (retail.screenContext().owner() != HostScreenOwner::MushaField ||
        retail.view().pendingInput != PendingInputKind::MushaField) {
        return false;
    }

    MushaInputFrame input;
    switch (action) {
    case ShellAction::PageUp:
    case ShellAction::PageDown:
        // These keys have no WWMUSYA field action. Submitting the default
        // frame would still advance the yielded runtime step and debit time.
        return true;
    case ShellAction::Up: input.up = true; break;
    case ShellAction::Down: input.down = true; break;
    case ShellAction::Left: input.left = true; break;
    case ShellAction::Right: input.right = true; break;
    case ShellAction::Confirm: input.confirm = true; break;
    case ShellAction::Back: input.back = true; break;
    }

    const auto accepted = retail.submitMushaInputAt(
        input, retail.screenContext().generation, hostTick);
    sync_shell_to_retail(shell, retail.view(), retail.screenContext());
    return accepted;
}

} // namespace pm2
