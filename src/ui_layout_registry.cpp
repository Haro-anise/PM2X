#include "pm2/ui_layout_registry.hpp"

#include "pm2/new_game_setup.hpp"
#include "pm2/pc98_layout.hpp"
#include "pm2/pc98_text.hpp"
#include "pm2/startup_selector.hpp"
#include "pm2/pc98_host_layout.hpp"

#include <algorithm>
#include <array>
#include <string>
#include <vector>

namespace pm2 {
namespace {

void addLayer(Pm2UiLayoutDetails& details, Pm2UiLayerKind layer) {
    if (std::find(details.ordered_visual_layers.begin(),
                  details.ordered_visual_layers.end(), layer) ==
        details.ordered_visual_layers.end()) {
        details.ordered_visual_layers.push_back(layer);
    }
}

void appendEvidence(Pm2UiLayoutDetails& details, std::string evidence) {
    if (!details.source_evidence_tag.empty())
        details.source_evidence_tag += ";";
    details.source_evidence_tag += std::move(evidence);
}

Pm2FocusRect focusRect(const Pm2CanonicalRect& rect) noexcept {
    return {rect.x, rect.y, rect.width, rect.height};
}

Pm2FocusRect pc98GraphRect(Pm2Pc98GraphRect rect) noexcept {
    return focusRect(Pm2CanonicalGeometry::fromPc98GraphRect(rect));
}

Pm2FocusRect logicalRect(const Pc98EntryRect& sourceRect) noexcept {
    if (!sourceRect.valid()) return {};
    return pc98GraphRect({sourceRect.xBytes, sourceRect.yScanline,
                          sourceRect.widthBytes,
                          sourceRect.heightScanlines});
}

void addMainCommandTargets(const PM2GameStateView& view,
                           Pm2UiLayoutDetails& details) {
    constexpr std::size_t count = Pc98MainCommandLayout::hitBoxes.size();
    if (view.command.entries.size() != count) {
        appendEvidence(details,
                       "WIDCMND target table unavailable: expected 9 command rows");
        return;
    }
    details.focus_targets.reserve(count);
    for (std::size_t index = 0; index < count; ++index) {
        details.focus_targets.push_back({
            static_cast<int>(index),
            focusRect(Pc98MainCommandLayout::canonicalBounds(index)),
            view.command.entries[index].enabled,
            static_cast<int>(index),
        });
    }
}

bool sourceOptionWidthPixels(std::string_view option, int& widthPixels,
                             std::string& error) {
    widthPixels = 0;
    std::vector<Pc98TextToken> tokens;
    if (!decodePc98Text(option, tokens, error)) return false;
    // WIDSLCT LENGTH_ATM/STRLENGTH counts the raw option bytes, and
    // TANGO_LEN copies that count into WORD_LENGTH/WIDMSIZX. One source
    // graph byte projects to eight host pixels, independent of render size.
    if (option.size() >
        static_cast<std::size_t>(32767 / kPc98GraphBytePixelWidth)) {
        error = "PC-98 selector option width is invalid or too large";
        return false;
    }
    widthPixels = static_cast<int>(option.size()) *
                  kPc98GraphBytePixelWidth;
    return true;
}

void addSelectorTargets(const PM2GameStateView& view,
                        Pm2UiLayoutDetails& details) {
    appendEvidence(details, "PC-98/KOSO4/WIDSLCT.ASM");
    Pm2SourceSelectorLayout sourceLayout;
    std::string error;
    if (!build_source_selector_layout(view, sourceLayout, error)) {
        appendEvidence(details, "source selector layout unavailable: " + error);
        return;
    }
    if (!view.sourceSelectorOrigin.has_value() &&
        sourceLayout.origin.x == kPc98InitialDialogSelector.x &&
        sourceLayout.origin.y == kPc98InitialDialogSelector.y) {
        appendEvidence(details, "WID1X/Y_INIT default selector origin");
    }
    details.focus_targets.reserve(sourceLayout.optionBounds.size());
    for (std::size_t index = 0; index < sourceLayout.optionBounds.size(); ++index) {
        details.focus_targets.push_back({
            static_cast<int>(index), sourceLayout.optionBounds[index],
            true,
            static_cast<int>(index),
        });
    }
}

// TYPE2/3/4 share the dynamic WID2LOC table. WIDAREA_MAX differs:
// 16,16,10. Controls use PAGE_RECMAX[0], not the current page count.
void addSmallWIDMULTItemTargets(const PM2GameStateView& view,
                               Pm2UiLayoutDetails& details) {
    appendEvidence(details, "PC-98/KOSO4/WIDMULT.ASM:TYPE2LOCCALC+PAGE_SET+LOC_CHECK");
    const int total = std::clamp(view.pendingOptionCount, 0, 256);
    const int capacity = view.pendingItemSelectorType == 4 ? 10 : 16;
    const int pages = (total + capacity - 1) / capacity;
    if (!pages) return;
    const int page = std::clamp(view.item.page, 0, pages - 1);
    const int base = page * capacity;
    const int visible = std::min(capacity, total - base);
    for (int slot = 0; slot < visible; ++slot) {
        const int index = base + slot;
        if (index >= static_cast<int>(view.pendingOptions.size())) break;
        const auto pos = Pc98WIDMULTItemLayout::cellAt(slot, total);
        details.focus_targets.push_back({index,
            pc98GraphRect({pos.xBytes,pos.yScanline,
                Pc98WIDMULTItemLayout::cellHitWidthBytes,
                Pc98WIDMULTItemLayout::cellHitHeightScanlines}),true,slot});
    }
    int slot = std::min(total, capacity);
    if (view.item.cancelEnabled && slot < 18) {
        const auto pos = Pc98WIDMULTItemLayout::controlCellAt(slot++,total,view.item.xBytes,view.item.y);
        details.focus_targets.push_back({Pc98WIDMULTShopLayout::cancelSemanticId,
            pc98GraphRect({pos.xBytes+5,pos.yScanline+6,12,33}),true,capacity});
    }
    if (pages > 1 && slot < 18) {
        const auto pos = Pc98WIDMULTItemLayout::controlCellAt(slot,total,view.item.xBytes,view.item.y);
        for(int command=0;command<2;++command)
            details.focus_targets.push_back({command==0 ? Pc98WIDMULTShopLayout::pageDownSemanticId : Pc98WIDMULTShopLayout::pageUpSemanticId,
                pc98GraphRect({pos.xBytes+5,pos.yScanline-6+34*command,12,33}),
                command==0 ? page>0 : page+1<pages,capacity+1+command});
    }
    if(view.item.functionEnabled){
        details.focus_targets.push_back({Pc98WIDMULTShopLayout::removeWeaponSemanticId,pc98GraphRect({2,160,12,33}),true,20});
        details.focus_targets.push_back({Pc98WIDMULTShopLayout::removeArmorSemanticId,pc98GraphRect({2,194,12,33}),true,21});
    }
}

void addWIDMULTType1ItemTargets(const PM2GameStateView& view,
                                Pm2UiLayoutDetails& details) {
    appendEvidence(details,
                   "PC-98/KOSO4/WIDMULT.ASM:WID1LOCX/Y+WIDAREA_MAX+PAGE_SET");
    const int itemCount = std::clamp(view.pendingOptionCount, 0, 256);
    const int page = Pc98WIDMULTShopLayout::normalizedPage(
        itemCount, view.item.page);
    const int pageBase = Pc98WIDMULTShopLayout::pageRecordBase(
        itemCount, page);
    const auto remainingNames = view.pendingOptions.size() >
            static_cast<std::size_t>(pageBase)
        ? view.pendingOptions.size() - static_cast<std::size_t>(pageBase)
        : 0U;
    const auto count = std::min({
        static_cast<std::size_t>(
            Pc98WIDMULTShopLayout::visibleRecordCount(
                itemCount, page)),
        remainingNames, Pc98WIDMULTShopLayout::productCells.size()});
    details.focus_targets.reserve(count);
    for (std::size_t row = 0; row < count; ++row) {
        const int sourceIndex = pageBase + static_cast<int>(row);
        const auto source = Pc98WIDMULTShopLayout::productCells[row];
        details.focus_targets.push_back({
            sourceIndex,
            pc98GraphRect({source.xBytes, source.yScanline,
                           Pc98WIDMULTShopLayout::productCellHitWidthBytes,
                           Pc98WIDMULTShopLayout::productCellHitHeightScanlines}),
            true,
            static_cast<int>(row),
        });
    }

    const auto controlBounds = [](Pc98GraphByteScanlineAnchor origin,
                                  int widthBytes, int heightScanlines) {
        return pc98GraphRect({origin.xBytes, origin.yScanline,
                              widthBytes, heightScanlines});
    };
    if (view.item.cancelEnabled) {
        details.focus_targets.push_back({
            Pc98WIDMULTShopLayout::cancelSemanticId,
            controlBounds(itemCount < 12 ? Pc98GraphByteScanlineAnchor{Pc98WIDMULTShopLayout::productCells[static_cast<std::size_t>(itemCount)].xBytes+5,Pc98WIDMULTShopLayout::productCells[static_cast<std::size_t>(itemCount)].yScanline+6} : Pc98WIDMULTShopLayout::cancelControlOrigin(),
                          Pc98WIDMULTShopLayout::cancelControlHitWidthBytes,
                          Pc98WIDMULTShopLayout::cancelControlHitHeightScanlines),
            true,
            Pc98WIDMULTShopLayout::productMaxVisibleCells,
        });
    }
    if(view.item.functionEnabled){
        details.focus_targets.push_back({Pc98WIDMULTShopLayout::removeWeaponSemanticId,pc98GraphRect({2,160,12,33}),true,20});
        details.focus_targets.push_back({Pc98WIDMULTShopLayout::removeArmorSemanticId,pc98GraphRect({2,194,12,33}),true,21});
    }
    if (Pc98WIDMULTShopLayout::pageCount(itemCount) > 1) {
        for (int command = 0;
             command < Pc98WIDMULTShopLayout::pageControlCount; ++command) {
            const bool pageAvailable = command == 0
                ? page > 0
                : page + 1 < Pc98WIDMULTShopLayout::pageCount(itemCount);
            const auto semanticId = command == 0
                ? Pc98WIDMULTShopLayout::pageDownSemanticId
                : Pc98WIDMULTShopLayout::pageUpSemanticId;
            details.focus_targets.push_back({
                semanticId,
                controlBounds(
                    Pc98WIDMULTShopLayout::pageControlOrigin(
                        command, view.item.cancelEnabled),
                    Pc98WIDMULTShopLayout::pageControlHitWidthBytes,
                    Pc98WIDMULTShopLayout::pageControlHitHeightScanlines),
                pageAvailable,
                Pc98WIDMULTShopLayout::productMaxVisibleCells +
                    (view.item.cancelEnabled ? 1 : 0) + command,
            });
        }
    }
}


bool birthdayDate(const NewGameSetupState& state, int monthOffset,
                  int day, NewGameSetupDate& date) noexcept {
    if (state.calendarStartYear < 1 || state.calendarStartMonth < 1 ||
        state.calendarStartMonth > 12 || monthOffset < 0 || monthOffset >= 12)
        return false;
    const int absoluteMonth = state.calendarStartMonth - 1 + monthOffset;
    const int year = state.calendarStartYear + absoluteMonth / 12;
    const int month = absoluteMonth % 12 + 1;
    if (day < 1 || day > newGameSetupMonthDays(year, month)) {
        return false;
    }
    date = {year, month, day};
    return true;
}

void addEntryTargets(const NewGameSetupState& state,
                     Pm2UiLayoutDetails& details) {
    addLayer(details, Pm2UiLayerKind::BasePresentation);
    switch (state.stage) {
    case NewGameSetupStage::FamilyName:
    case NewGameSetupStage::DaughterName: {
        appendEvidence(details, "PC-98/WIDNAME.ASM");
        for (int button = Pc98EntryNameLayout::firstCharacterButton;
             button <= Pc98EntryNameLayout::backspaceButton; ++button) {
            const auto rect = Pc98EntryNameLayout::hitButton(button);
            // WIDNAME accepts NEXT even for an empty name (WID_CHECK
            // displays message 4); BS at length zero is a harmless no-op.
            const bool enabled = true;
            details.focus_targets.push_back({
                button - 1, logicalRect(rect), enabled, button - 1});
        }
        break;
    }
    case NewGameSetupStage::GuardianAge: {
        appendEvidence(details, "PC-98/WIDAGE.ASM");
        for (int digit = 0; digit < Pc98EntryAgeLayout::digitCount; ++digit) {
            details.focus_targets.push_back({
                digit, logicalRect(Pc98EntryAgeLayout::digit(digit)), true, digit});
        }
        const bool canConfirm = state.guardianAge >= 10 &&
            state.daughterBirthday.year > 0 &&
            state.daughterBirthday.month >= 1 &&
            state.daughterBirthday.month <= 12;
        details.focus_targets.push_back({
            Pc98EntryAgeLayout::confirmSemanticId,
            logicalRect(Pc98EntryAgeLayout::confirm()), canConfirm,
            Pc98EntryAgeLayout::confirmSemanticId});
        break;
    }
    case NewGameSetupStage::DaughterBirthday:
    case NewGameSetupStage::GuardianBirthday: {
        appendEvidence(details, "PC-98/WIDBORTH.ASM");
        if (state.calendarStartYear < 1 || state.calendarStartMonth < 1 ||
            state.calendarStartMonth > 12) {
            appendEvidence(details, "invalid source birthday calendar; no targets");
            break;
        }
        int sourceOrder = 0;
        for (int monthOffset = 0; monthOffset < 12; ++monthOffset) {
            for (int day = 1; day <= 31; ++day) {
                NewGameSetupDate date;
                if (!birthdayDate(state, monthOffset, day, date)) continue;
                const int firstWeekday =
                    newGameSetupWeekday(date.year, date.month, 1);
                const auto rect = Pc98EntryBirthdayLayout::dayCell(
                    monthOffset, day, firstWeekday,
                    newGameSetupMonthDays(date.year, date.month));
                if (!rect.valid()) continue;
                const int semanticId = monthOffset * 32 + day - 1;
                // WIDBORTH keeps a valid February 29 pointer target for hover;
                // its selection loop rejects committing that date separately.
                details.focus_targets.push_back({
                    semanticId, logicalRect(rect), true, sourceOrder++});
            }
        }
        break;
    }
    case NewGameSetupStage::BloodType: {
        appendEvidence(details, "PC-98/WIDBLOOD.ASM");
        for (int choice = 0; choice < Pc98EntryBloodTypeLayout::choiceCount;
             ++choice) {
            details.focus_targets.push_back({
                choice, logicalRect(Pc98EntryBloodTypeLayout::choice(choice)),
                true, choice});
        }
        break;
    }
    case NewGameSetupStage::Inactive:
    case NewGameSetupStage::Complete:
        appendEvidence(details, "PC-98/WIDNAME/WIDAGE/WIDBORTH/WIDBLOOD");
        break;
    }
}

void addSaveLoadTargets(const PM2GameStateView& view,
                        Pm2UiLayoutDetails& details) {
    appendEvidence(details, "PC-98/KOSO11/WIDDATSL.ASM:CUR_AREA_XY");
    // AREA_CHECK counts all ten rows, independent of PARASHOW or occupancy.
    for (int slot = 1; slot <= Pc98SaveLoadLayout::mainRowCount; ++slot) {
        const int top = Pc98SaveLoadLayout::mainFrameOrigin.yScanline +
            slot * Pc98SaveLoadLayout::mainRowStepScanlines +
            Pc98SaveLoadLayout::rowTextOffsetScanlines;
        details.focus_targets.push_back({
            slot,
            pc98GraphRect({Pc98SaveLoadLayout::mainCursorAreaXBytes, top,
                           Pc98SaveLoadLayout::mainCursorAreaWidthBytes,
                           Pc98SaveLoadLayout::cursorAreaHeightScanlines}),
            true, slot - 1});
    }
    for(int row=0;row<view.disk.sideMenuLines&&row<Pc98SaveLoadLayout::maxSideMenuLines;++row) {
        const int top = Pc98SaveLoadLayout::mainFrameOrigin.yScanline +
            Pc98SaveLoadLayout::rowTextOffsetScanlines+row*Pc98SaveLoadLayout::sideRowStepScanlines;
        details.focus_targets.push_back({
            11+row,
            pc98GraphRect({Pc98SaveLoadLayout::sideCursorAreaXBytes, top,
                           Pc98SaveLoadLayout::sideCursorAreaWidthBytes,
                           Pc98SaveLoadLayout::cursorAreaHeightScanlines}),
            true, Pc98SaveLoadLayout::mainRowCount+row});
    }
}

} // namespace

bool build_source_selector_layout(const PM2GameStateView& view,
                                  Pm2SourceSelectorLayout& layout,
                                  std::string& error) {
    layout = {};
    error.clear();
    if (view.text.glyphWidth != 16 && view.text.glyphWidth != 32) {
        error = "unsupported PC-98 selector cell width";
        return false;
    }

    Pc98Anchor origin;
    if (view.sourceSelectorOrigin.has_value()) {
        origin = *view.sourceSelectorOrigin;
        if (origin.domain != Pc98CoordinateDomain::Selector) {
            error = "source selector origin has the wrong coordinate domain";
            return false;
        }
    } else {
        // WIDSLCT initializes WID1X/Y from these source constants until
        // SLCPOS changes them. Rendering already used this same default.
        origin = kPc98InitialDialogSelector;
    }

    const int count = std::min(
            std::max(view.pendingOptionCount, 0),
            static_cast<int>(std::min<std::size_t>(
                view.pendingOptions.size(), 256U)));
    if (count <= 0) {
        error = "no pending source selector options";
        return false;
    }

    int maximumOptionWidth =
        Pc98SelectorLayout::minimumOptionWidthBytes *
        kPc98GraphBytePixelWidth;
    for (int index = 0; index < count; ++index) {
        int optionWidth = 0;
        const auto option = std::string_view(
            view.pendingOptions[static_cast<std::size_t>(index)]);
        if (!sourceOptionWidthPixels(option, optionWidth, error)) {
            return false;
        }
        maximumOptionWidth = std::max(maximumOptionWidth, optionWidth);
    }
    if (maximumOptionWidth <= 0) {
        error = "source selector options have no printable width";
        return false;
    }

    const auto textOrigin = Pc98SelectorLayout::textOrigin(origin);
    if (textOrigin.xBytes < 0 || textOrigin.yScanline < 0 ||
        textOrigin.xBytes > 32767 / kPc98GraphBytePixelWidth) {
        error = "source selector origin is outside the supported source plane";
        return false;
    }
    const int textX = projectPc98GraphByteX(textOrigin.xBytes);
    const int sourceTextHeight =
        count * Pc98SelectorLayout::optionHitHeightScanlines +
        Pc98SelectorLayout::windowBottomMarginScanlines;
    layout.origin = origin;
    layout.optionWidthPixels = maximumOptionWidth;
    layout.textBounds = {textX, textOrigin.yScanline, maximumOptionWidth,
                         sourceTextHeight};
    layout.optionBounds.reserve(static_cast<std::size_t>(count));
    for (int index = 0; index < count; ++index) {
        const auto row = Pc98SelectorLayout::optionOrigin(origin, index);
        layout.optionBounds.push_back({
            textX, row.yScanline, maximumOptionWidth,
            Pc98SelectorLayout::optionHitHeightScanlines});
    }
    return true;
}

Pm2UiLayoutDetails build_ui_layout_details(
    const PM2GameStateView& view, const HostScreenContext& hostState) {
    Pm2UiLayoutDetails details;
    const auto surface = resolve_ui_surface(view, hostState);
    const auto owner = resolve_local_input_owner(view, hostState);

    if (hostState.baseOwner == HostScreenOwner::Retail && view.tournament.active) {
        appendEvidence(details, "PC-98/KOSO4/WIDTOUR.ASM");
        addLayer(details, Pm2UiLayerKind::BasePresentation);
        addLayer(details, Pm2UiLayerKind::TournamentBracket);
    }

    switch (surface) {
    case Pm2UiSurface::MainRoom:
        appendEvidence(details,
                       "PC-98/KOSO11/WIDCMND.ASM:TBL_CMND_AREA/TBL_CMND_XY");
        addLayer(details, Pm2UiLayerKind::BasePresentation);
        if (owner == Pm2LocalInputOwner::MainCommand)
            addMainCommandTargets(view, details);
        break;
    case Pm2UiSurface::Schedule:
        appendEvidence(details, "PC-98/KOSO4/WIDSCHED.ASM+PICTUER.ASM");
        addLayer(details, Pm2UiLayerKind::BasePresentation);
        addLayer(details, Pm2UiLayerKind::Schedule);
        if (owner == Pm2LocalInputOwner::ItemSelector &&
            view.pendingInput == PendingInputKind::Dialog &&
            (view.pendingNative == "ITEMSLCT" || view.pendingNative == "ITEMST") &&
            view.pendingItemSelectorType >= 1 &&
            view.pendingItemSelectorType <= 4) {
            addLayer(details, Pm2UiLayerKind::Selector);
            if (view.pendingItemSelectorType == 1) addWIDMULTType1ItemTargets(view, details);
            else addSmallWIDMULTItemTargets(view, details);
        } else if (owner == Pm2LocalInputOwner::Selector &&
            (view.pendingNative == "SLCT" || view.pendingNative == "SLCTX" ||
             view.pendingNative == "WWMUSYA")) {
            addLayer(details, Pm2UiLayerKind::Selector);
            addSelectorTargets(view, details);
        }
        break;
    case Pm2UiSurface::Selector:
        addLayer(details, Pm2UiLayerKind::BasePresentation);
        addLayer(details, Pm2UiLayerKind::Selector);
        if (owner == Pm2LocalInputOwner::Selector &&
            (view.pendingNative == "SLCT" || view.pendingNative == "SLCTX" ||
             view.pendingNative == "WWMUSYA")) {
            addSelectorTargets(view, details);
        } else {
            appendEvidence(details, "PC-98 selector subtype has no Q03 target producer");
        }
        break;
    case Pm2UiSurface::Entry:
        addEntryTargets(view.newGameSetup, details);
        break;
    case Pm2UiSurface::ItemSelector:
        addLayer(details, Pm2UiLayerKind::BasePresentation);
        addLayer(details, Pm2UiLayerKind::Selector);
        if (owner == Pm2LocalInputOwner::ItemSelector &&
            view.pendingInput == PendingInputKind::Dialog &&
            (view.pendingNative == "ITEMSLCT" || view.pendingNative == "ITEMST") &&
            view.pendingItemSelectorType == 1) {
            addWIDMULTType1ItemTargets(view, details);
        } else if (owner == Pm2LocalInputOwner::ItemSelector &&
                   view.pendingInput == PendingInputKind::Dialog &&
                   (view.pendingNative == "ITEMSLCT" || view.pendingNative == "ITEMST") &&
                   view.pendingItemSelectorType >= 2 && view.pendingItemSelectorType <= 4) {
            addSmallWIDMULTItemTargets(view, details);
        } else {
            appendEvidence(details,
                           "PC-98/WIDMULT.ASM item targets belong to their screen queue");
        }
        break;
    case Pm2UiSurface::SaveLoad:
        addLayer(details, Pm2UiLayerKind::BasePresentation);
        addLayer(details, Pm2UiLayerKind::HostModal);
        if (view.pendingInput == PendingInputKind::Dialog &&
            (view.pendingNative == "SLCT" || view.pendingNative == "SLCTX")) {
            addLayer(details, Pm2UiLayerKind::Selector);
            addSelectorTargets(view, details);
        } else if (view.pendingInput == PendingInputKind::SaveLoad) {
            addSaveLoadTargets(view, details);
        } else if (view.pendingHostWait == PendingHostWaitKind::UserAck) {
            details.focus_targets.push_back({0, {0, 0, 640, 400}, true, 0});
        } else {
            appendEvidence(details,
                           "PC-98/WIDDIRSL subtype has no Q04 target producer");
        }
        break;
    case Pm2UiSurface::Dialogue:
        addLayer(details, Pm2UiLayerKind::BasePresentation);
        addLayer(details, Pm2UiLayerKind::Dialogue);
        if (owner == Pm2LocalInputOwner::DialogueAcknowledgement) {
            details.focus_targets.push_back({
                0, {0, 0, 640, 480}, true, 0});
            appendEvidence(details,
                           "host UserAck semantic target covers the logical viewport");
        } else {
            appendEvidence(details, "PC-98/WIDTEXT dialogue layout is retained");
        }
        break;
    case Pm2UiSurface::Opening:
        addLayer(details, Pm2UiLayerKind::BasePresentation);
        if (owner == Pm2LocalInputOwner::DialogueAcknowledgement) {
            details.focus_targets.push_back({
                0, {0, 0, 640, 480}, true, 0});
            appendEvidence(details,
                           "Opening UserAck semantic target covers the logical viewport");
        } else if (owner == Pm2LocalInputOwner::Selector &&
                   (view.pendingNative == "SLCT" ||
                    view.pendingNative == "SLCTX")) {
            addLayer(details, Pm2UiLayerKind::Selector);
            addSelectorTargets(view, details);
        } else {
            appendEvidence(details, "Opening targets remain with the presentation owner");
        }
        break;
    case Pm2UiSurface::MushaField:
    case Pm2UiSurface::Battle:
        addLayer(details, Pm2UiLayerKind::BasePresentation);
        if ((owner == Pm2LocalInputOwner::Battle ||
             owner == Pm2LocalInputOwner::DialogueAcknowledgement) &&
            view.pendingHostWait == PendingHostWaitKind::UserAck) {
            addLayer(details, Pm2UiLayerKind::Dialogue);
            details.focus_targets.push_back({
                0, {0, 0, 640, 480}, true, 0});
            appendEvidence(details,
                           "Field/battle UserAck covers the logical viewport");
        } else if ((owner == Pm2LocalInputOwner::Battle ||
                    owner == Pm2LocalInputOwner::Selector) &&
                   view.pendingInput == PendingInputKind::Dialog &&
                   (view.pendingNative == "SLCT" ||
                    view.pendingNative == "SLCTX" ||
                    view.pendingNative == "WWMUSYA")) {
            addLayer(details, Pm2UiLayerKind::Selector);
            addSelectorTargets(view, details);
        } else if ((owner == Pm2LocalInputOwner::Battle ||
                    owner == Pm2LocalInputOwner::ItemSelector) &&
                   view.pendingInput == PendingInputKind::Dialog &&
                   (view.pendingNative == "ITEMSLCT" || view.pendingNative == "ITEMST") &&
                   view.pendingItemSelectorType >= 1 && view.pendingItemSelectorType <= 4) {
            addLayer(details, Pm2UiLayerKind::Selector);
            if (view.pendingItemSelectorType == 1) addWIDMULTType1ItemTargets(view, details);
            else addSmallWIDMULTItemTargets(view, details);
        } else {
            appendEvidence(details,
                           "surface-specific targets remain with their owner");
        }
        break;
    case Pm2UiSurface::Unknown:
        appendEvidence(details, "unclassified surface; no focus targets");
        break;
    }
    return details;
}

} // namespace pm2
