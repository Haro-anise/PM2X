// PM2X PC98 native: the production renderer reads the original display state.
// The live PC-98 display page and committed palette are the single source of
// truth.  This module deliberately does NOT infer/reconstruct a scene from the
// semantic GameStateView (girl/room/HUD reconstruction layers).
#include "pm2/pm2_renderer.hpp"
#include "pm2/pc98_video_presenter.hpp"
#include "pm2/display_palette.hpp"
#include "pm2/pc98_layout.hpp"
#include "pm2/pc98_text.hpp"
#include "pm2/pc98_mini_font.hpp"
#include "pm2/pc98_video_wid.hpp"
#include "pm2/pc98_system_palette.hpp"
#include "pm2/new_game_setup.hpp"
#include "pm2/ui_layout_snapshot.hpp"
#include "pm2/ui_layout_registry.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace pm2 {
namespace {
constexpr int kWidth = 640;
constexpr int kHeight = 400;
constexpr int kHostHeight = 480;

void blankHost(Image& frame) {
    frame.width = kWidth;
    frame.height = kHostHeight;
    frame.pixels.assign(std::size_t(kWidth) * kHostHeight * 4U, 0U);
    for (std::size_t i = 3; i < frame.pixels.size(); i += 4)
        frame.pixels[i] = 255U;
}

// Direct C++ NAMEIN output uses these small PC-98 indexed primitives. Ordinary
// game scenes never enter this path; their source commands must have committed
// every pixel to Pc98VideoState before rendering.
void plot(Image& page, int x, int y, Pc98Rgb color) {
    if (x < 0 || x >= kWidth || y < 0 || y >= kHeight) return;
    const auto index = (std::size_t(y) * kWidth + std::size_t(x)) * 4U;
    page.pixels[index] = color.r;
    page.pixels[index + 1] = color.g;
    page.pixels[index + 2] = color.b;
    page.pixels[index + 3] = 255;
}

bool blitNameInAsset(Image& page, const Pc98PaletteTable& palette,
                     const std::vector<std::uint8_t>& pixels,
                     const std::vector<std::uint8_t>& coverage,
                     int width, int height, int originX, int originY) {
    if (width <= 0 || height <= 0) return false;
    const auto count = std::size_t(width) * std::size_t(height);
    if (pixels.size() != count || coverage.size() != count) return false;
    for (int y = 0; y < height; ++y) {
        if (y + originY < 0 || y + originY >= kHeight) continue;
        for (int x = 0; x < width; ++x) {
            if (x + originX < 0 || x + originX >= kWidth) continue;
            const auto index = std::size_t(y) * width + x;
            if (coverage[index] != 0U)
                plot(page, originX + x, originY + y,
                     resolve_source_color(palette, pixels[index]));
        }
    }
    return true;
}

// NAMEIN's native C++ routine uses the external PC-98 glyph atlas directly.
// No host font substitution or resizing.
void drawGlyphText(Image& page, const Pc98PaletteTable& palette,
                   const Pc98GlyphAtlas* atlas, std::string_view shiftJis,
                   int x, int y, int colorIndex, int lineAdvance) {
    if (!atlas || shiftJis.empty()) return;
    std::vector<Pc98TextToken> tokens;
    std::string error;
    if (!decodePc98Text(shiftJis, tokens, error)) return;
    const int startX = x;
    const auto color = resolve_source_color(
        palette, static_cast<std::uint8_t>(colorIndex & 15));
    for (const auto& token : tokens) {
        if (token.lineBreak) {
            x = startX;
            y += std::max(1, lineAdvance);
            continue;
        }
        const auto found = atlas->glyphs.find(token.glyph);
        if (found != atlas->glyphs.end()) {
            const auto& bitmap = found->second;
            if (bitmap.width > 0 && bitmap.height > 0 &&
                bitmap.coverage.size() ==
                    std::size_t(bitmap.width) * std::size_t(bitmap.height)) {
                for (int gy = 0; gy < bitmap.height; ++gy) {
                    for (int gx = 0; gx < bitmap.width; ++gx) {
                        if (bitmap.coverage[std::size_t(gy) * bitmap.width + gx])
                            plot(page, x + gx, y + gy, color);
                    }
                }
            }
            x += std::max(1, bitmap.width);
        } else {
            x += pc98GlyphCellWidth(token.glyph, 16);
        }
    }
}

// WIDNAME.ASM STRING_PUT / STRING_PUTG: clear the source region and
// apply the original three VTXPOR passes, not a single host-font draw.
void fillNameInRect(Image& page, const Pc98PaletteTable& palette,
                    int x1, int y1, int x2, int y2, int index) {
    const auto color = resolve_source_color(palette, static_cast<std::uint8_t>(index));
    for (int y = y1; y <= y2; ++y)
        for (int x = x1; x <= x2; ++x) plot(page, x, y, color);
}
void drawNameInString(Image& page, const Pc98PaletteTable& palette,
                      const Pc98GlyphAtlas* atlas, std::string_view text,
                      int x, int y, bool gold = false) {
    if (gold) {
        drawGlyphText(page, palette, atlas, text, x, y + 2, 14, 16);
        drawGlyphText(page, palette, atlas, text, x, y, 7, 16);
        drawGlyphText(page, palette, atlas, text, x, y + 1, 12, 16);
    } else {
        drawGlyphText(page, palette, atlas, text, x, y + 2, 9, 16);
        drawGlyphText(page, palette, atlas, text, x, y, 0, 16);
        drawGlyphText(page, palette, atlas, text, x, y + 1, 0, 16);
    }
}
void drawNameInPrompt(Image& page, const Pc98PaletteTable& palette,
                      const Pc98GlyphAtlas* atlas, std::string_view text,
                      int x, int y) {
    // SCRN_MSG_CLEAR: inclusive graph-byte endpoints, 19 scanlines.
    fillNameInRect(page, palette, x, y, x + 41 * 8 - 1, y + 18, 10);
    drawNameInString(page, palette, atlas, text, x, y);
}

// NAMEIN is a source-native interactive subprogram, not an ordinary committed
// background frame. Preserve its original PT1 frame and WIDNAME/WIDBORTH
// geometry instead of recreating a separate bitmap compositor.
void drawMiniNumber(Image& page, const Pc98PaletteTable& palette,
                    int x, int y, int value, int color, bool twelve) {
    const auto text = std::to_string(value);
    const auto ink = resolve_source_color(palette, static_cast<std::uint8_t>(color));
    for (const char digit : text) {
        const auto rows = pc98MiniDigitRows(digit, twelve);
        for (std::size_t gy = 0; gy < rows.size(); ++gy) {
            for (int gx = 0; gx < 8; ++gx) {
                if (rows[gy] & (0x80U >> gx))
                    plot(page, x + gx, y + static_cast<int>(gy), ink);
            }
        }
        x += 8;
    }
}

void drawMiniNumberField(Image& page, const Pc98PaletteTable& palette,
                         int x, int y, int width, int value, int color) {
    // WIDBORTH.ASM's MINI_STR_CLR fills an 8-scanline cell in palette 0,
    // followed by a one-scanline baseline in palette 9. The combined date row
    // keeps its decoration from FRMBORTL/FRMBORTR; do not add per-field edges.
    const auto background = resolve_source_color(palette, 0);
    const auto baseline = resolve_source_color(palette, 9);
    for (int dy = 0; dy < 8; ++dy)
        for (int dx = 0; dx < width * 8; ++dx)
            plot(page, x + dx, y + dy, background);
    for (int dx = 0; dx < width * 8; ++dx)
        plot(page, x + dx, y + 8, baseline);

    if (value < 0) return; // CLR_DATE_SET: cleared field, no digits yet.
    const auto text = std::to_string(value);
    const auto padding = std::max(0, width - static_cast<int>(text.size()));
    drawMiniNumber(page, palette, x + padding * 8, y, value, color, false);
}

bool drawPc98NameSetup(Image& page, const PM2GameStateView& view,
                       const Pc98GlyphAtlas* glyphs,
                       const Pc98VisualCatalog* visuals,
                       const Pm2UiLayoutSnapshot* uiSnapshot,
                       std::string& error,
                       const Pc98PaletteTable* paletteOverride) {
    const auto& setup = view.newGameSetup;
    const bool birthday = setup.stage == NewGameSetupStage::DaughterBirthday ||
                          setup.stage == NewGameSetupStage::GuardianBirthday;
    auto palette = paletteOverride ? *paletteOverride :
        pc98ResidentPaletteBank()[pc98NameSetupPaletteRecord(setup.stage)];
    // NAMEIN selects resident PALET.PT1 records 14/15. V98SETCLR's output
    // mode is global hardware state, so apply the same committed mode to the
    // selected resident record instead of leaving the C++ subprogram in color
    // after the surrounding source session selected LCD/BW.
    applyPc98PaletteOutputMode(palette, view.pc98DisplayMode);
    page.width = kWidth;
    page.height = kHeight;
    page.pixels.assign(std::size_t(kWidth) * kHeight * 4U, 255U);
    const auto bg = resolve_source_color(palette, 10);
    for (int y = 0; y < kHeight; ++y)
        for (int x = 0; x < kWidth; ++x) plot(page, x, y, bg);
    const auto blitFrame = [&](std::string_view name, int x, int y) {
        if (!visuals) return;
        const auto* image = visuals->newGameFrame(name);
        if (!image) {
            const auto reason = visuals->newGameFrameDiagnostic(name);
            if (!reason.empty()) error += "PC-98 NAMEIN asset: " + reason + "\n";
            return;
        }
        blitNameInAsset(page, palette, image->indexedPixels, image->alpha,
                        image->width, image->height, x, y);
    };
    blitFrame(birthday ? "FRMBORTL.PT1" : "FRMNAMEL.PT1", 0, 0);
    blitFrame(birthday ? "FRMBORTR.PT1" : "FRMNAMER.PT1", 320, 0);
    const int focus = uiSnapshot ? uiSnapshot->selected_semantic_id : -1;
    if (setup.stage == NewGameSetupStage::FamilyName ||
        setup.stage == NewGameSetupStage::DaughterName) {
        std::string_view prompt =
            setup.stage == NewGameSetupStage::FamilyName
                ? "\x82\xa0\x82\xc8\x82\xbd\x82\xcc\x96\xbc\x8e\x9a\x82\xf0\x8b\xb3\x82\xa6\x82\xc4\x89\xba\x82\xb3\x82\xa2\x81\x69\x82\x57\x95\xb6\x8e\x9a\x88\xc8\x93\xe0\x81\x6a"
                : "\x81\x40\x96\xba\x82\xc9\x96\xbc\x91\x4f\x82\xf0\x95\x74\x82\xaf\x82\xc4\x89\xba\x82\xb3\x82\xa2\x81\x69\x82\x57\x95\xb6\x8e\x9a\x88\xc8\x93\xe0\x81\x6a";
        if (setup.namePrompt == 4) prompt = "\x81\x40\x81\x40\x81\x40\x81\x40\x81\x40\x81\x40\x82\xc8\x82\xdc\x82\xa6\x82\xaa\x82\xd9\x82\xb5\x82\xa2\x82\xcc";
        if (setup.namePrompt == 5) prompt = "\x81\x40\x81\x40\x81\x40\x81\x40\x81\x40\x81\x40\x81\x40\x81\x45\x81\x45\x81\x45\x81\x45\x81\x45\x81\x45";

        fillNameInRect(page, palette, 18 * 8, 136, 61 * 8 - 1, 162, 10);
        fillNameInRect(page, palette, 15 * 8, 152, 64 * 8 - 1, 328, 10);
        const int promptY = Pc98EntryNameLayout::promptYScanline +
            Pc98EntryNameLayout::promptTextLine * 24;
        // WIDNAME_OPEN and the family-name confirmation clear the message
        // area before FEDIN/COLOR_OL; the next prompt appears on return.
        if (!paletteOverride || setup.stage != NewGameSetupStage::FamilyName) {
            drawNameInPrompt(page, palette, glyphs, prompt,
                             Pc98EntryNameLayout::promptXByte * 8, promptY);
        }
        drawNameInString(page, palette, glyphs, setup.nameBuffer,
                         Pc98EntryNameLayout::nameBuffer().xBytes * 8,
                         Pc98EntryNameLayout::nameBuffer().yScanline, true);
        for (int button = Pc98EntryNameLayout::firstCharacterButton;
             button <= Pc98EntryNameLayout::backspaceButton; ++button) {
            const auto bounds = Pc98EntryNameLayout::button(button);
            const std::string_view text =
                button <= Pc98EntryNameLayout::lastCharacterButton
                    ? newGameSetupNameButton(button)
                    : button == Pc98EntryNameLayout::finishButton
                        ? "\x82\xa8\x82\xed\x82\xe8"
                        : "\x82\xe0\x82\xc7\x82\xe9";
            drawNameInString(page, palette, glyphs, text,
                             bounds.xBytes * 8, bounds.yScanline,
                             (focus + 1) == button);
        }
    } else if (birthday) {
        const std::string_view prompt =
            setup.stage == NewGameSetupStage::DaughterBirthday
                ? "\x96\xba\x82\xcc\x92\x61\x90\xb6\x93\xfa\x82\xcd\x82\xa2\x82\xc2\x82\xc5\x82\xb7\x82\xa9\x81\x48"
                : "\x82\xa0\x82\xc8\x82\xbd\x82\xcc\x92\x61\x90\xb6\x93\xfa\x82\xcd\x82\xa2\x82\xc2\x82\xc5\x82\xb7\x82\xa9\x81\x48";
        drawNameInPrompt(page, palette, glyphs, prompt,
                         Pc98EntryBirthdayLayout::promptXByte * 8,
                         Pc98EntryBirthdayLayout::promptYScanline);
        for (int index = 0; index < Pc98EntryBirthdayLayout::monthCount;
             ++index) {
            const int absoluteMonth = setup.calendarStartMonth - 1 + index;
            const int year = setup.calendarStartYear + absoluteMonth / 12;
            const int month = absoluteMonth % 12 + 1;
            const auto panel = Pc98EntryBirthdayLayout::monthPanel(index);
            blitFrame("FRMBWEEK.PT1", panel.xBytes * 8,
                      panel.yScanline - 7);
            drawMiniNumber(page, palette, (panel.xBytes +
                Pc98EntryBirthdayLayout::yearHeaderOffsetBytes) * 8,
                panel.yScanline +
                    Pc98EntryBirthdayLayout::yearHeaderOffsetScanlines,
                year, 15, false);
            // WIDBORTH.ASM HEAD_DISP calls DECSTR, STRZTS, ADD SI,3,
            // then MGXPRN. The two-character field begins with a blank
            // for months 1..9. MGXPRN advances one 8-pixel cell for that
            // blank, so the visible digit must occupy the SECOND cell.
            drawMiniNumber(page, palette, (panel.xBytes +
                Pc98EntryBirthdayLayout::monthHeaderOffsetBytes) * 8 +
                (month < 10 ? 8 : 0),
                panel.yScanline +
                    Pc98EntryBirthdayLayout::monthHeaderOffsetScanlines,
                month, 15, true);
            const int firstDay = newGameSetupWeekday(year, month, 1);
            const int days = newGameSetupMonthDays(year, month);
            for (int day = 1; day <= days; ++day) {
                const auto cell = Pc98EntryBirthdayLayout::dayCell(
                    index, day, firstDay, days);
                if (!cell.valid()) continue;
                const int color = focus == index * 32 + day - 1
                    ? 14 : ((firstDay + day - 1) % 7 == 0 ? 13 : 15);
                // WIDBORTH.ASM DAYS_DISP also uses the two-character
                // DECSTR/STRZTS/ADD SI,3 field. Single-digit dates have
                // a leading blank that advances the MGXPRN X cursor.
                drawMiniNumber(page, palette, cell.xBytes * 8 +
                               (day < 10 ? 8 : 0),
                               cell.yScanline, day, color, true);
            }
        }
        // WIDBORTH enters with CLR_DATE_SET before the first hit-test. All
        // three fields must already have their palette-0 body and palette-9
        // baseline even when there is no selected day yet.
        drawMiniNumberField(page, palette, Pc98EntryBirthdayLayout::dateYearXByte * 8,
            Pc98EntryBirthdayLayout::dateScanline, Pc98EntryBirthdayLayout::dateYearWidth, -1, 15);
        drawMiniNumberField(page, palette, Pc98EntryBirthdayLayout::dateMonthXByte * 8,
            Pc98EntryBirthdayLayout::dateScanline, Pc98EntryBirthdayLayout::dateMonthWidth, -1, 15);
        drawMiniNumberField(page, palette, Pc98EntryBirthdayLayout::dateDayXByte * 8,
            Pc98EntryBirthdayLayout::dateScanline, Pc98EntryBirthdayLayout::dateDayWidth, -1, 15);
        if (focus >= 0) {
            const int monthOffset = focus / 32;
            const int day = focus % 32 + 1;
            if (monthOffset < Pc98EntryBirthdayLayout::monthCount) {
                const int absoluteMonth = setup.calendarStartMonth - 1 +
                                          monthOffset;
                const int year = setup.calendarStartYear + absoluteMonth / 12;
                const int month = absoluteMonth % 12 + 1;
                if (day <= newGameSetupMonthDays(year, month)) {
                    drawMiniNumberField(page, palette,
                        Pc98EntryBirthdayLayout::dateYearXByte * 8,
                        Pc98EntryBirthdayLayout::dateScanline,
                        Pc98EntryBirthdayLayout::dateYearWidth, year, 15);
                    drawMiniNumberField(page, palette,
                        Pc98EntryBirthdayLayout::dateMonthXByte * 8,
                        Pc98EntryBirthdayLayout::dateScanline,
                        Pc98EntryBirthdayLayout::dateMonthWidth, month, 15);
                    drawMiniNumberField(page, palette,
                        Pc98EntryBirthdayLayout::dateDayXByte * 8,
                        Pc98EntryBirthdayLayout::dateScanline,
                        Pc98EntryBirthdayLayout::dateDayWidth, day, 15);
                }
            }
        }
    } else if (setup.stage == NewGameSetupStage::GuardianAge) {
        constexpr std::string_view prompt =
            "\x81\x40\x81\x40\x81\x40\x82\xa0\x82\xc8\x82\xbd\x82\xcc\x94\x4e\x97\xee\x82\xf0\x8b\xb3\x82\xa6\x82\xc4\x89\xba\x82\xb3\x82\xa2";
        const int promptY = Pc98EntryNameLayout::promptYScanline +
            Pc98EntryNameLayout::promptTextLine * 24;
        // WIDAGE.ASM AGE_CLEAR / ALL_MES_CLEAR, then AGE_SHOW.
        fillNameInRect(page, palette, 18 * 8, 136, 61 * 8 - 1, 162, 10);
        fillNameInRect(page, palette, 15 * 8, 152, 64 * 8 - 1, 328, 10);
        drawNameInPrompt(page, palette, glyphs, prompt,
                         Pc98EntryNameLayout::promptXByte * 8, promptY);
        const auto ageDigit = [&](int digit, int x, int y, bool gold) {
            // JAPAN.ASM AGE_DSP_STR_TBL contains fullwidth ０..９.
            const char bytes[]{static_cast<char>(0x82),
                               static_cast<char>(0x4f + digit)};
            drawNameInString(page, palette, glyphs, std::string_view(bytes, 2), x, y, gold);
        };
        if (setup.guardianAgeHasInput) {
            if (setup.guardianAge >= 10)
                ageDigit(setup.guardianAge / 10 % 10,
                         Pc98EntryAgeLayout::displayTens().xBytes * 8,
                         Pc98EntryAgeLayout::displayTens().yScanline, true);
            ageDigit(setup.guardianAge % 10,
                     Pc98EntryAgeLayout::displayOnes().xBytes * 8,
                     Pc98EntryAgeLayout::displayOnes().yScanline, true);
        }
        for (int digit = 0; digit < Pc98EntryAgeLayout::digitCount; ++digit) {
            const auto cell = Pc98EntryAgeLayout::digit(digit);
            ageDigit(digit, cell.xBytes * 8, cell.yScanline, focus == digit);
        }
        // FUNC_KETTEI in JAPAN.ASM: active string is おわり, not the
        // commented-out 決定. WIDAGE uses the same WIDNAME print routines.
        const auto confirm = Pc98EntryAgeLayout::confirm();
        drawNameInString(page, palette, glyphs, "\x82\xa8\x82\xed\x82\xe8",
                         confirm.xBytes * 8, confirm.yScanline,
                         focus == Pc98EntryAgeLayout::confirmSemanticId);
    } else if (setup.stage == NewGameSetupStage::BloodType) {
        fillNameInRect(page, palette, 15 * 8, 152, 64 * 8 - 1, 328, 10);
        constexpr std::string_view prompt =
            "\x81\x40\x81\x40\x81\x40\x81\x40\x96\xba\x82\xcc\x8c\x8c\x89\x74\x8c\x5e\x82\xf0\x8b\xb3\x82\xa6\x82\xc4\x89\xba\x82\xb3\x82\xa2";
        const int promptY = Pc98EntryNameLayout::promptYScanline +
            Pc98EntryNameLayout::promptTextLine * 24;
        drawNameInPrompt(page, palette, glyphs, prompt,
                         Pc98EntryNameLayout::promptXByte * 8, promptY);
        constexpr std::array<std::string_view, 4> types{
            "\x82\x60", "\x82\x61", "\x82\x6e", "\x82\x60\x82\x61"};
        for (int i = 0; i < Pc98EntryBloodTypeLayout::choiceCount; ++i) {
            const auto cell = Pc98EntryBloodTypeLayout::choice(i);
            drawNameInString(page, palette, glyphs, types[static_cast<std::size_t>(i)],
                             cell.xBytes * 8, cell.yScanline, focus == i);
        }
    }
    return true;
}

void copySourceIntoHost(const Image& page, Image& frame) {
    blankHost(frame);
    constexpr std::size_t rowBytes = std::size_t(kWidth) * 4U;
    constexpr int top = (kHostHeight - kHeight) / 2;
    for (int y = 0; y < kHeight; ++y) {
        const auto from = page.pixels.begin() +
                          static_cast<std::ptrdiff_t>(y * rowBytes);
        auto to = frame.pixels.begin() +
                  static_cast<std::ptrdiff_t>((y + top) * rowBytes);
        std::copy_n(from, rowBytes, to);
        for (std::size_t x = 3; x < rowBytes; x += 4) to[x] = 255U;
    }
}
} // namespace

bool PM2Renderer::render(const HostScreenContext& screen,
                         SceneId retailScene,
                         const PM2GameStateView* retailView,
                         Image& frame, std::string& error,
                         const Image* /*battleBackdrop*/,
                         const Pm2UiLayoutSnapshot* uiSnapshot,
                         PresentationInputViewport* inputViewport,
                         const Pc98PaletteTable* nameSetupPalette) const {
    error.clear();
    (void)retailScene;
    if (inputViewport) *inputViewport = {0, 40, kWidth, kHeight};
    if (!screen.ownsRetail()) {
        blankHost(frame);
        return true;
    }
    if (!retailView) {
        error = "PC-98 screen owner has no retail source state";
        return false;
    }
    // P98F(3) applies globally at scanout, including before the next DAC write.
    const auto palette = resolve_pc98_display_palette(retailView->palette,
                                                       retailView->pc98DisplayMode);
    Image sourcePage;
    if (retailView->pendingInput == PendingInputKind::NewGameSetup) {
        if (!drawPc98NameSetup(sourcePage, *retailView, glyphs_, visuals_,
                               uiSnapshot, error, nameSetupPalette)) return false;
        copySourceIntoHost(sourcePage, frame);
        return true;
    }
    const RetailBackgroundState* sourceBackground = &retailView->background;
    RetailBackgroundState diskErrorBackground;
    if (retailView->sourceDiskErrorWindowOpen) {
        diskErrorBackground = retailView->background;
        std::string diagnostic;
        static_cast<void>(Pc98VideoWid::drawDiskErrorWindow(
            diskErrorBackground, retailView->sourceDiskErrorFilename,
            glyphs_, diagnostic));
        sourceBackground = &diskErrorBackground;
        if (!diagnostic.empty()) error = diagnostic;
    }
    RetailBackgroundState selectorBackground;
    if (retailView->pendingInput == PendingInputKind::Dialog &&
        retailView->sourceSelectorTextRasterized &&
        !retailView->sourceSelectorFocusLive &&
        !retailView->disk.open && !retailView->sourceDiskErrorWindowOpen &&
        retailView->pendingSelection >= 0) {
        Pm2SourceSelectorLayout selector;
        std::string layoutError;
        if (build_source_selector_layout(*retailView, selector, layoutError) &&
            static_cast<std::size_t>(retailView->pendingSelection) <
                selector.optionBounds.size()) {
            const auto row = Pc98SelectorLayout::optionOrigin(
                selector.origin, retailView->pendingSelection);
            if (row.xBytes >= 0 && row.yScanline >= 0) {
                selectorBackground = *sourceBackground;
                Pc98VideoWid::invertSelectorRow(selectorBackground, Pc98ByteRect{
                    Pc98ByteX{static_cast<unsigned>(row.xBytes)},
                    static_cast<unsigned>(row.yScanline),
                    static_cast<unsigned>(selector.optionWidthPixels / 8), 19U});
                sourceBackground = &selectorBackground;
            }
        }
    }
    std::string presentError;
    if (!Pc98VideoPresenter::renderSourcePage(
            *sourceBackground, palette, sourcePage, presentError)) {
        // Fail loudly instead of compositing invented layers.
        blankHost(frame);
        error = presentError;
        return false;
    }
    copySourceIntoHost(sourcePage, frame);
    return true;
}
} // namespace pm2
