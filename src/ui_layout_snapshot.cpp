#include "pm2/ui_layout_snapshot.hpp"

#include <sstream>
#include <utility>

namespace pm2 {
namespace {

bool isItemSelector(const PM2GameStateView& view) noexcept {
    return view.pendingNative == "ITEMSLCT" || view.pendingNative == "ITEMST";
}

bool isSelector(const PM2GameStateView& view) noexcept {
    return view.pendingNative == "SLCT" || view.pendingNative == "SLCTX";
}

bool isSaveLoad(const PM2GameStateView& view) noexcept {
    return view.pendingInput == PendingInputKind::SaveLoad ||
           view.disk.open;
}

const char* hostOwnerName(HostScreenOwner owner) noexcept {
    switch (owner) {
    case HostScreenOwner::Shell: return "shell";
    case HostScreenOwner::Retail: return "retail";
    case HostScreenOwner::MushaField: return "musha-field";
    case HostScreenOwner::Battle: return "battle";
    case HostScreenOwner::Modal: return "modal";
    }
    return "unknown-owner";
}

const char* modalName(HostScreenModal modal) noexcept {
    switch (modal) {
    case HostScreenModal::None: return "none";
    case HostScreenModal::SaveLoad: return "save-load";
    }
    return "unknown-modal";
}

const char* pendingInputName(PendingInputKind input) noexcept {
    switch (input) {
    case PendingInputKind::None: return "none";
    case PendingInputKind::MainMenu: return "main-menu";
    case PendingInputKind::Dialog: return "dialog";
    case PendingInputKind::SaveLoad: return "save-load";
    case PendingInputKind::MushaField: return "musha-field";
    case PendingInputKind::NewGameSetup: return "new-game-setup";
    }
    return "unknown-input";
}

const char* hostWaitName(PendingHostWaitKind wait) noexcept {
    switch (wait) {
    case PendingHostWaitKind::None: return "none";
    case PendingHostWaitKind::Timer1: return "timer-1";
    case PendingHostWaitKind::Timer2: return "timer-2";
    case PendingHostWaitKind::Timer7: return "timer-7";
    case PendingHostWaitKind::UserAck: return "user-ack";
    case PendingHostWaitKind::MouseButton: return "mouse-button";
    }
    return "unknown-wait";
}

std::string basePresentationIdentity(const PM2GameStateView& view,
                                     const HostScreenContext& hostState,
                                     Pm2UiSurface surface) {
    std::string identity = hostOwnerName(hostState.baseOwner);
    identity.push_back(':');
    if (!view.currentProgram.empty()) {
        identity += view.currentProgram;
    } else {
        identity += toString(surface);
    }
    return identity;
}

std::string sourceEvidenceTag(const PM2GameStateView& view,
                              const HostScreenContext& hostState) {
    std::ostringstream out;
    out << "PM2GameStateView.currentProgram=" << view.currentProgram
        << ";pendingInput=" << pendingInputName(view.pendingInput)
        << ";pendingNative=" << view.pendingNative
        << ";pendingHostWait=" << hostWaitName(view.pendingHostWait)
        << ";sourceStepRevision=" << view.totalSteps
        << ";HostScreenContext.baseOwner=" << hostOwnerName(hostState.baseOwner)
        << ";modal=" << modalName(hostState.modal)
        << ";generation=" << hostState.generation;
    if (view.sourceSelectorOrigin) {
        out << ";sourceSelectorOrigin=(" << view.sourceSelectorOrigin->x << ','
            << view.sourceSelectorOrigin->y << ','
            << static_cast<int>(view.sourceSelectorOrigin->domain) << ')';
    }
    return out.str();
}

std::string layoutToken(const PM2GameStateView& view,
                        const HostScreenContext& hostState,
                        Pm2UiSurface surface,
                        const Pm2UiLayoutDetails& details,
                        int selectedSemanticId) {
    std::ostringstream out;
    out << hostState.generation << '|' << hostOwnerName(hostState.baseOwner)
        << '|' << modalName(hostState.modal) << '|' << toString(surface)
        << '|' << view.currentProgram << '|' << pendingInputName(view.pendingInput)
        << '|' << view.pendingNative << '|' << hostWaitName(view.pendingHostWait)
        << "|source-step-revision=" << view.totalSteps
        << '|' << selectedSemanticId << '|' << details.pointer_hover_semantic_id
        << '|' << details.source_evidence_tag;
    if (view.sourceSelectorOrigin) {
        out << "|origin=" << view.sourceSelectorOrigin->x << ','
            << view.sourceSelectorOrigin->y << ','
            << static_cast<int>(view.sourceSelectorOrigin->domain);
    }
    for (const auto layer : details.ordered_visual_layers) {
        out << "|layer=" << static_cast<int>(layer);
    }
    for (const auto& target : details.focus_targets) {
        out << "|target=" << target.semantic_id << ',' << target.bounds.x << ','
            << target.bounds.y << ',' << target.bounds.width << ','
            << target.bounds.height << ',' << target.enabled << ','
            << target.source_order;
    }
    return out.str();
}

} // namespace

Pm2UiLayoutSnapshot::Pm2UiLayoutSnapshot(
    Pm2UiSurface surfaceValue,
    std::string basePresentationIdentityValue,
    std::vector<Pm2UiLayerKind> orderedVisualLayersValue,
    std::vector<Pm2FocusTarget> focusTargetsValue,
    int selectedSemanticIdValue,
    int pointerHoverSemanticIdValue,
    Pm2LocalInputOwner localInputOwnerValue,
    std::optional<Pc98Anchor> sourceSelectorOriginValue,
    std::string sourceEvidenceTagValue,
    std::uint64_t layoutGenerationValue,
    std::size_t sourceStepRevisionValue,
    std::string layoutTokenValue)
    : surface(surfaceValue),
      base_presentation_identity(std::move(basePresentationIdentityValue)),
      ordered_visual_layers(std::move(orderedVisualLayersValue)),
      focus_targets(std::move(focusTargetsValue)),
      selected_semantic_id(selectedSemanticIdValue),
      pointer_hover_semantic_id(pointerHoverSemanticIdValue),
      local_input_owner(localInputOwnerValue),
      source_selector_origin(std::move(sourceSelectorOriginValue)),
      source_evidence_tag(std::move(sourceEvidenceTagValue)),
      layout_generation(layoutGenerationValue),
      source_step_revision(sourceStepRevisionValue),
      layout_token(std::move(layoutTokenValue)) {}

Pm2UiSurface resolve_ui_surface(const PM2GameStateView& view,
                                const HostScreenContext& hostState) noexcept {
    if (hostState.modal == HostScreenModal::SaveLoad)
        return Pm2UiSurface::SaveLoad;

    switch (hostState.baseOwner) {
    case HostScreenOwner::Shell:
        return Pm2UiSurface::Unknown;
    case HostScreenOwner::MushaField:
        return Pm2UiSurface::MushaField;
    case HostScreenOwner::Battle:
        return Pm2UiSurface::Battle;
    case HostScreenOwner::Modal:
        return Pm2UiSurface::Unknown;
    case HostScreenOwner::Retail:
        break;
    }

    if (isSaveLoad(view)) return Pm2UiSurface::SaveLoad;
    if (view.pendingHostWait == PendingHostWaitKind::UserAck)
        return Pm2UiSurface::Dialogue;
    if (view.pendingInput == PendingInputKind::NewGameSetup)
        return Pm2UiSurface::Entry;
    if (view.pendingInput == PendingInputKind::MushaField)
        return Pm2UiSurface::MushaField;
    if (view.schedule.active) return Pm2UiSurface::Schedule;
    if (view.pendingInput == PendingInputKind::MainMenu)
        return Pm2UiSurface::MainRoom;
    if (isItemSelector(view)) return Pm2UiSurface::ItemSelector;
    if (isSelector(view) || view.pendingInput == PendingInputKind::Dialog)
        return Pm2UiSurface::Selector;
    return Pm2UiSurface::Unknown;
}

Pm2LocalInputOwner resolve_local_input_owner(
    const PM2GameStateView& view) noexcept {
    if (isSaveLoad(view))
        return Pm2LocalInputOwner::SaveLoadConfirmation;
    if (view.pendingHostWait == PendingHostWaitKind::UserAck)
        return Pm2LocalInputOwner::DialogueAcknowledgement;
    if (view.pendingInput == PendingInputKind::NewGameSetup)
        return Pm2LocalInputOwner::NewGameEntry;
    if (view.pendingInput == PendingInputKind::MainMenu)
        return Pm2LocalInputOwner::MainCommand;
    if (isItemSelector(view))
        return Pm2LocalInputOwner::ItemSelector;
    if (isSelector(view) || view.pendingInput == PendingInputKind::Dialog)
        return Pm2LocalInputOwner::Selector;
    if (view.pendingInput == PendingInputKind::MushaField)
        return Pm2LocalInputOwner::MushaField;
    return Pm2LocalInputOwner::None;
}

Pm2LocalInputOwner resolve_local_input_owner(
    const PM2GameStateView& view, const HostScreenContext& hostState) noexcept {
    if (hostState.modal == HostScreenModal::SaveLoad)
        return Pm2LocalInputOwner::SaveLoadConfirmation;
    switch (hostState.baseOwner) {
    case HostScreenOwner::Shell:
        return Pm2LocalInputOwner::None;
    case HostScreenOwner::Battle:
        return Pm2LocalInputOwner::Battle;
    case HostScreenOwner::MushaField:
        // The encounter/camp prompt is opened before BATLE_MODE, while the
        // field still owns the backdrop. Give the suspended source UI input
        // priority without changing the field/battle return owner.
        if (view.pendingHostWait == PendingHostWaitKind::UserAck)
            return Pm2LocalInputOwner::DialogueAcknowledgement;
        if (view.pendingInput == PendingInputKind::Dialog)
            return resolve_local_input_owner(view);
        if (view.pendingInput == PendingInputKind::MushaField)
            return Pm2LocalInputOwner::MushaField;
        return Pm2LocalInputOwner::None;
    case HostScreenOwner::Modal:
        return Pm2LocalInputOwner::None;
    case HostScreenOwner::Retail:
        return resolve_local_input_owner(view);
    }
    return Pm2LocalInputOwner::None;
}

Pm2UiLayoutSnapshot resolve_ui_layout_snapshot(
    const PM2GameStateView& view, const HostScreenContext& hostState,
    const Pm2UiLayoutDetails& details, int hostSelectedSemanticId) {
    const auto surface = resolve_ui_surface(view, hostState);
    const auto owner = resolve_local_input_owner(view, hostState);
    int selectedSemanticId = hostSelectedSemanticId;
    if (owner == Pm2LocalInputOwner::MainCommand) {
        selectedSemanticId = view.command.selected;
    } else if (owner == Pm2LocalInputOwner::Selector ||
               owner == Pm2LocalInputOwner::ItemSelector) {
        if (view.pendingNative == "WWMUSYA" && view.sourceSelectorFocusLive)
            selectedSemanticId = view.sourceSelectorFocusedOption;
        else if (view.pendingSelection >= 0)
            selectedSemanticId = view.pendingSelection;
    } else if (owner == Pm2LocalInputOwner::Battle &&
               view.pendingInput == PendingInputKind::Dialog) {
        if (hostSelectedSemanticId >= 0)
            selectedSemanticId = hostSelectedSemanticId;
        else if (view.pendingSelection >= 0)
            selectedSemanticId = view.pendingSelection;
    }

    auto evidence = sourceEvidenceTag(view, hostState);
    if (!details.source_evidence_tag.empty())
        evidence += ";layout=" + details.source_evidence_tag;
    return Pm2UiLayoutSnapshot{
        surface,
        basePresentationIdentity(view, hostState, surface),
        details.ordered_visual_layers,
        details.focus_targets,
        selectedSemanticId,
        details.pointer_hover_semantic_id,
        owner,
        view.sourceSelectorOrigin,
        std::move(evidence),
        hostState.generation,
        view.totalSteps,
        layoutToken(view, hostState, surface, details, selectedSemanticId),
    };
}

const char* toString(Pm2UiSurface surface) noexcept {
    switch (surface) {
    case Pm2UiSurface::Unknown: return "unknown";
    case Pm2UiSurface::Entry: return "entry";
    case Pm2UiSurface::Opening: return "opening";
    case Pm2UiSurface::MainRoom: return "main-room";
    case Pm2UiSurface::Selector: return "selector";
    case Pm2UiSurface::ItemSelector: return "item-selector";
    case Pm2UiSurface::SaveLoad: return "save-load";
    case Pm2UiSurface::Dialogue: return "dialogue";
    case Pm2UiSurface::MushaField: return "musha-field";
    case Pm2UiSurface::Battle: return "battle";
    case Pm2UiSurface::Schedule: return "schedule";
    }
    return "unknown";
}

const char* toString(Pm2LocalInputOwner owner) noexcept {
    switch (owner) {
    case Pm2LocalInputOwner::None: return "none";
    case Pm2LocalInputOwner::NewGameEntry: return "new-game-entry";
    case Pm2LocalInputOwner::MainCommand: return "main-command";
    case Pm2LocalInputOwner::Selector: return "selector";
    case Pm2LocalInputOwner::ItemSelector: return "item-selector";
    case Pm2LocalInputOwner::SaveLoadConfirmation: return "save-load-confirmation";
    case Pm2LocalInputOwner::DialogueAcknowledgement:
        return "dialogue-acknowledgement";
    case Pm2LocalInputOwner::MushaField: return "musha-field";
    case Pm2LocalInputOwner::Battle: return "battle";
    }
    return "none";
}

} // namespace pm2
