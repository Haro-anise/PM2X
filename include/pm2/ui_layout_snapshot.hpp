#pragma once

#include "pm2/game_state_view.hpp"
#include "pm2/host_screen_context.hpp"
#include "pm2/ui_focus.hpp"

#include <cstdint>
#include <cstddef>
#include <optional>
#include <string>
#include <vector>

namespace pm2 {

// Presentation classifications are derived from the live PM2 projection and
// host owner. They do not represent or mutate a second gameplay scene state.
enum class Pm2UiSurface {
    Unknown,
    Entry,
    Opening,
    MainRoom,
    Selector,
    ItemSelector,
    SaveLoad,
    Dialogue,
    MushaField,
    Battle,
    Schedule,
};

enum class Pm2LocalInputOwner {
    None,
    NewGameEntry,
    MainCommand,
    Selector,
    ItemSelector,
    SaveLoadConfirmation,
    DialogueAcknowledgement,
    MushaField,
    Battle,
};

// Layers are values supplied by a screen layout producer. Q02 only creates
// the common contract; screen queues add source-backed layer order and targets.
enum class Pm2UiLayerKind {
    BasePresentation,
    Selector,
    Schedule,
    Dialogue,
    HostModal,
    TournamentBracket,
};

struct Pm2UiLayoutDetails {
    std::vector<Pm2UiLayerKind> ordered_visual_layers;
    std::vector<Pm2FocusTarget> focus_targets;
    int pointer_hover_semantic_id{-1};
    std::string source_evidence_tag;
};

// This value is immutable after construction so renderer and input code can
// safely consume the same per-frame classification, geometry, and selection.
struct Pm2UiLayoutSnapshot {
    const Pm2UiSurface surface;
    const std::string base_presentation_identity;
    const std::vector<Pm2UiLayerKind> ordered_visual_layers;
    const std::vector<Pm2FocusTarget> focus_targets;
    const int selected_semantic_id;
    const int pointer_hover_semantic_id;
    const Pm2LocalInputOwner local_input_owner;
    const std::optional<Pc98Anchor> source_selector_origin;
    const std::string source_evidence_tag;
    const std::uint64_t layout_generation;
    // PC-98 interpreter instruction count captured with this source yield.
    const std::size_t source_step_revision;
    const std::string layout_token;

    Pm2UiLayoutSnapshot(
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
        std::string layoutTokenValue);
};

[[nodiscard]] Pm2UiSurface resolve_ui_surface(
    const PM2GameStateView& view, const HostScreenContext& hostState) noexcept;

// The one-argument form classifies PM2-local waits. Call the overload with
// HostScreenContext when top-level modal/Battle/Musha ownership is available.
[[nodiscard]] Pm2LocalInputOwner resolve_local_input_owner(
    const PM2GameStateView& view) noexcept;
[[nodiscard]] Pm2LocalInputOwner resolve_local_input_owner(
    const PM2GameStateView& view, const HostScreenContext& hostState) noexcept;

[[nodiscard]] Pm2UiLayoutSnapshot resolve_ui_layout_snapshot(
    const PM2GameStateView& view, const HostScreenContext& hostState,
    const Pm2UiLayoutDetails& details = {},
    int hostSelectedSemanticId = -1);

[[nodiscard]] const char* toString(Pm2UiSurface surface) noexcept;
[[nodiscard]] const char* toString(Pm2LocalInputOwner owner) noexcept;

} // namespace pm2
