#include "pm2/retail_session.hpp"
#include "pm2/retail_shell_bridge.hpp"
#include "pm2/pc98_save.hpp"
#include "pm2/pm2_renderer.hpp"
#include "pm2/pc98_host_input.hpp"
#include "pm2/pc98_mini_font.hpp"
#include "pm2/pc98_system_palette.hpp"
#include "pm2/pc98_text.hpp"

#include <algorithm>
#include <array>
#include "pm2/pc98_tick_scheduler.hpp"
#include <chrono>
#include <cstddef>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <tuple>
#include <vector>

namespace fs = std::filesystem;

namespace {

void require(bool condition, const std::string& message) {
    if (!condition) throw std::runtime_error(message);
}

struct Fixture {
    fs::path root;

    Fixture()
        : root(fs::temp_directory_path() /
               ("pm2x-userwait-" + std::to_string(
                   std::chrono::steady_clock::now().time_since_epoch().count()))) {
        fs::create_directories(root);
        std::ofstream(root / "LIBINDEX.DIR")
            << "OPENPT*A  a\r\n*         a\r\n";
        std::ofstream(root / "NAMEFILE.EMS");
    }

    ~Fixture() {
        std::error_code error;
        fs::remove_all(root, error);
    }

    void writeScript(std::string_view body) const {
        std::ofstream script(root / "F1PT.GNX", std::ios::binary);
        script << body << "\r\nRET\r\n";
        if (!script) throw std::runtime_error("cannot write input fixture");
    }
};

void requireWaiting(pm2::RetailSession& retail, const char* context) {
    require(retail.view().pendingNative == "WAITU",
            std::string(context) + ": source WAITU not pending");
    require(retail.progress().kind == pm2::RetailProgressKind::UserAcknowledgement,
            std::string(context) + ": wrong host wait classification");
}

void addSolidTestGlyphs(pm2::Pc98GlyphAtlas& atlas,
                        std::string_view shiftJisText) {
    std::vector<pm2::Pc98TextToken> tokens;
    std::string error;
    require(pm2::decodePc98VtxText(shiftJisText, tokens, error),
            "could not decode test VTX text: " + error);
    for (const auto& token : tokens) {
        if (token.lineBreak) continue;
        const bool ank = token.glyph >= pm2::kPc98AnkGlyphBase &&
                         token.glyph < pm2::kPc98KanaGlyphBase;
        const int width = ank ? 8 : 16;
        atlas.glyphs[token.glyph] = pm2::Pc98GlyphBitmap{
            width, 16, std::vector<std::uint8_t>(
                           static_cast<std::size_t>(width * 16), 0xffU)};
    }
}

void appendLe16(std::string& bytes, unsigned value) {
    bytes.push_back(static_cast<char>(value & 0xffU));
    bytes.push_back(static_cast<char>((value >> 8U) & 0xffU));
}

void writeSolidPt1Rect(const fs::path& root, std::string_view name,
                       unsigned widthBytes, unsigned height,
                       std::uint8_t color) {
    const auto planeBytes = static_cast<std::size_t>(widthBytes) * height;
    std::string bytes;
    for (const auto field : {1U, 0U, 0U, widthBytes, height,
                             static_cast<unsigned>(planeBytes * 4U)}) {
        appendLe16(bytes, field);
    }
    for (unsigned plane = 0; plane < 4U; ++plane) {
        const char value = (color & (1U << plane)) != 0U
                               ? static_cast<char>(0xff)
                               : static_cast<char>(0);
        bytes.append(planeBytes, value);
    }
    bytes.append(12U, '\0');
    std::ofstream output(root / std::string(name), std::ios::binary);
    output.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    if (!output) throw std::runtime_error("cannot write solid PT1 fixture");
}

std::size_t framePixelOffset(const pm2::Image& image, int x, int y) {
    return (static_cast<std::size_t>(y + 40) * image.width +
            static_cast<std::size_t>(x)) * 4U;
}

void testSourceMouseSequence() {
    for (bool right : {false, true}) {
        Fixture fixture;
        fixture.writeScript("USERDEMO=0\r\nWAITU\r\nMUSWRD\r\nBUTTON_AFTER=DX\r\nDONE=1");
        pm2::RetailSession retail(fixture.root);
        retail.session().setInteractive(true);
        retail.session().start("F1PT.GNX");
        retail.session().setHostMouseButtons(true, false);
        (void)retail.advanceAt(0);
        requireWaiting(retail, "held at entry");
        retail.setHostMouseButtonsAt(true, true, 1);
        retail.setHostMouseButtonsAt(false, true, 2);
        requireWaiting(retail, "still held");
        retail.setHostMouseButtonsAt(false, false, 3);
        requireWaiting(retail, "released, waiting for new click");
        require(retail.session().runtime().variable("PM2_USER_WAIT_MOUSE_RELEASED") == 1,
                "release phase not recorded");
        retail.setHostMouseButtonsAt(!right, right, 4);
        require(!retail.session().active() &&
                    retail.session().runtime().variable("DONE") == 1,
                "single fresh click failed to complete WAITU");
        require(retail.session().runtime().variable("BUTTON_AFTER") == 0x0101,
                "WAITU must consume MSCMOV/MUSWRD button-delay state");
        require(!retail.sourceMouseCursorVisible() &&
                    retail.session().runtime().variable("PM2_USER_WAIT_COUNT") == 1,
                "WAITU completion state incorrect");
    }
}

void testLiveWaitKeepsChordPhase() {
    Fixture fixture;
    fixture.writeScript("USERDEMO=0\r\nWAITU\r\nDONE=1");
    pm2::RetailSession live(fixture.root);
    live.session().setInteractive(true);
    live.session().start("F1PT.GNX");
    (void)live.advanceAt(0);
    requireWaiting(live, "live initial");
    requireWaiting(live, "live continuation");
    require(live.session().runtime().variable("PM2_USER_WAIT_MOUSE_RELEASED") == 1,
            "checkpoint lost released phase");
    live.setHostMouseButtonsAt(false, true, 4);
    require(!live.session().active() &&
                live.session().runtime().variable("DONE") == 1,
            "restored WAITU did not accept fresh right click");
}

void testDemoShortcutAndHostInputExtension() {
    Fixture fixture;
    fixture.writeScript("USERDEMO=55\r\nWAITU\r\nDONE=1");
    pm2::RetailSession demo(fixture.root);
    demo.session().setInteractive(true);
    demo.session().start("F1PT.GNX");
    (void)demo.advanceAt(0);
    require(!demo.session().active() && demo.session().runtime().variable("DONE") == 1,
            "USERDEMO=55 did not take the source immediate-return branch");
    require(!demo.sourceMouseCursorVisible(),
            "USERDEMO=55 incorrectly enabled the source cursor");

    fixture.writeScript("USERDEMO=55\r\nPM2_SOURCE_MOUSE_CURSOR_ACTIVE=1\r\nWAITU\r\nCURSOR_AFTER=PM2_SOURCE_MOUSE_CURSOR_ACTIVE\r\nDONE=1");
    pm2::RetailSession demoWithCursor(fixture.root);
    demoWithCursor.session().setInteractive(true);
    demoWithCursor.session().start("F1PT.GNX");
    (void)demoWithCursor.advanceAt(0);
    require(demoWithCursor.session().runtime().variable("CURSOR_AFTER") == 1,
            "USERWAIT_DEMO must not stop an existing cursor");

    fixture.writeScript("USERDEMO=0\r\nWAITU\r\nDONE=1");
    pm2::RetailSession keyboard(fixture.root);
    keyboard.session().setInteractive(true);
    keyboard.session().start("F1PT.GNX");
    (void)keyboard.advanceAt(0);
    requireWaiting(keyboard, "keyboard extension");
    require(keyboard.acknowledgeUserWait(keyboard.screenContext().generation),
            "host keyboard/touch acknowledgement extension rejected");
    (void)keyboard.advanceAt(1);
    require(!keyboard.sourceMouseCursorVisible(),
            "host acknowledgement did not stop the source cursor");
    require(!keyboard.session().active() &&
                keyboard.session().runtime().variable("DONE") == 1,
            "host acknowledgement extension failed to resume WAITU");
}

void testMuswatWaitsForStableTwoButtonPress() {
    for (int mask = 0; mask < 4; ++mask) {
        Fixture fixture;
        fixture.writeScript("CX=123\r\nMUSWAT\r\nDONE=1");
        pm2::RetailSession retail(fixture.root);
        retail.session().setInteractive(true);
        retail.session().start("F1PT.GNX");
        retail.session().setHostMouseButtons((mask & 1) != 0, (mask & 2) != 0);
        (void)retail.advanceAt(0);
        if (mask) {
            require(retail.view().pendingNative == "MUSWAT", "held button failed to suspend");
            retail.setHostMouseButtonsAt(false, false, 1);
        }
        require(retail.session().runtime().variable("DONE") == 1 &&
                    retail.session().runtime().variable("DX") == 0x0101 &&
                    retail.session().runtime().variable("CX") == 0 &&
                    retail.session().runtime().variable("PM2_MUSWAT_SAMPLE_COUNT") == 5,
                "MUSWAT failed to return on released snapshot");
    }
}

void testTxfReleaseWaitPreservesRegisters() {
    Fixture fixture;
    fixture.writeScript("BX=111\r\nCX=222\r\nDX=333\r\nSI=444\r\nDI=555\r\nBP=666\r\nTXF(258)\r\nDONE=1");
    pm2::RetailSession retail(fixture.root);
    retail.session().setInteractive(true);
    retail.session().start("F1PT.GNX");
    retail.session().setHostMouseButtons(true, true);
    (void)retail.advanceAt(0);
    require(retail.view().pendingNative == "TXF" &&
                retail.view().pendingHostWait == pm2::PendingHostWaitKind::MouseButton,
            "TXF AL=2 must suspend on held mouse buttons");
    retail.setHostMouseButtonsAt(false, true, 1);
    require(retail.session().runtime().variable("DONE") == 0,
            "TXF completed before both buttons were released");
    retail.setHostMouseButtonsAt(false, false, 2);
    const auto& r = retail.session().runtime();
    require(r.variable("DONE") == 1 && r.variable("AX") == 258 &&
                r.variable("BX") == 111 && r.variable("CX") == 222 &&
                r.variable("DX") == 333 && r.variable("SI") == 444 &&
                r.variable("DI") == 555 && r.variable("BP") == 666 &&
                r.variable("PM2_MUSWAT_SAMPLE_COUNT") == 5 &&
                r.variable("PM2_TX_WAIT") == 0,
            "TXF must not publish MUSWAT CPU register outputs");
}

void testMuswatLiveWaitProgress() {
    Fixture fixture;
    fixture.writeScript("MUSWAT\r\nDONE=1");
    pm2::RetailSession live(fixture.root);
    live.session().setInteractive(true);
    live.session().start("F1PT.GNX");
    live.session().setHostMouseButtons(true, true);
    (void)live.advanceAt(0);
    require(live.view().pendingNative == "MUSWAT", "missing held wait");
    live.setHostMouseButtonsAt(false, false, 4);
    (void)live.advanceAt(5);
    require(live.session().runtime().variable("DONE") == 1,
            "restored MUSWAT did not accept release");
}

void testPcAtMuswatUsesThirtySamples() {
    Fixture fixture;
    fixture.writeScript("MFLAG_MY=1\r\nMUSWAT\r\nDONE=1");
    pm2::RetailSession retail(fixture.root);
    retail.session().setInteractive(true);
    retail.session().start("F1PT.GNX");
    (void)retail.advanceAt(0);
    require(retail.session().runtime().variable("DONE") == 1,
            "stable released host snapshot should not require 30 display frames");
}

void testMswwatTextPauseBlinkAndPress() {
    Fixture fixture;
    fixture.writeScript("TXLC(5,1,90,0)\r\nTXOPEN(5)\r\nTXPAUSE\r\nDONE=1");
    pm2::RetailSession retail(fixture.root);
    retail.session().setInteractive(true);
    retail.session().start("F1PT.GNX");
    retail.enterRetailPresentation();
    (void)retail.advanceAt(0, 10000);
    require(retail.view().pendingNative == "TXPAUSE" &&
                retail.progress().kind ==
                    pm2::RetailProgressKind::UserAcknowledgement,
            "production TXPAUSE path did not suspend at text acknowledgement");
    const auto& window = retail.view().text.wids[5];
    require(window.open, "TXPAUSE fixture text window did not stay open");
    require(retail.sourceTextWaitCursorOrigin() ==
                std::pair{window.x + window.width / 2 - 2,
                          window.y + window.height - 8},
            "MSWWAT position did not use the source window center and lower edge");

    require(retail.sourceTextWaitCursorVisible() &&
                !retail.sourceTextWaitCursorOn(),
            "MSWWAT did not begin while both source buttons were off");
    (void)retail.pumpFrameAt(19, 10000);
    require(retail.sourceTextWaitCursorVisible() &&
                !retail.sourceTextWaitCursorOn(),
            "MSWWAT toggled before its 20-V-SYNC interval elapsed");
    (void)retail.pumpFrameAt(20, 10000);
    require(retail.sourceTextWaitCursorVisible() &&
                retail.sourceTextWaitCursorOn(),
            "MSWWAT did not switch to its ON bitmap at 20 ticks (phase=" +
                std::to_string(retail.session().runtime().variable(
                    "PM2_MSWWAT_PHASE")) + ", cycle=" +
                std::to_string(retail.session().runtime().variable(
                    "PM2_MSWWAT_TICK_IN_CYCLE")) + ")");
    (void)retail.pumpFrameAt(40, 10000);
    require(retail.sourceTextWaitCursorVisible() &&
                !retail.sourceTextWaitCursorOn(),
            "MSWWAT did not switch back to OFF after the second 20-tick interval");

    require(retail.setHostMouseButtonsAt(true, false, 41),
            "pressing one source button did not exit MSWWAT");
    require(!retail.sourceTextWaitCursorVisible() &&
                retail.session().runtime().variable("DONE") == 1,
            "MSWWAT press did not restore the underlay and resume TXPAUSE");

    Fixture singleClickFixture;
    singleClickFixture.writeScript(
        "TXLC(5,1,90,0)\r\nTXOPEN(5)\r\nTXPAUSE\r\nDONE=1");
    pm2::RetailSession singleClick(singleClickFixture.root);
    singleClick.session().setInteractive(true);
    singleClick.session().start("F1PT.GNX");
    (void)singleClick.advanceAt(0, 10000);
    require(singleClick.setHostMouseButtonsAt(true, false, 1),
            "single-button TXPAUSE mouse-down was not consumed");
    require(singleClick.session().runtime().variable("DONE") == 1,
            "a single-button press did not acknowledge the host text pause");
}

void testMswwatPhaseCarriesAcrossCalls() {
    Fixture fixture;
    fixture.writeScript(
        "TXLC(5,1,90,0)\r\nTXOPEN(5)\r\nTXPAUSE\r\nTXPAUSE\r\nDONE=1");
    pm2::RetailSession retail(fixture.root);
    retail.session().setInteractive(true);
    retail.session().start("F1PT.GNX");
    retail.enterRetailPresentation();
    (void)retail.advanceAt(0, 10000);
    require(retail.view().pendingNative == "TXPAUSE",
            "first source TXPAUSE was not reached");
    (void)retail.pumpFrameAt(20, 10000);
    require(retail.sourceTextWaitCursorVisible() &&
                retail.sourceTextWaitCursorOn(),
            "first MSWWAT call did not enter the ON CURSW state");
    require(retail.acknowledgeUserWait(retail.screenContext().generation),
            "first MSWWAT wait could not resume from keyboard acknowledgement");
    (void)retail.advanceAt(21, 10000);
    require(retail.view().pendingNative == "TXPAUSE" &&
                retail.sourceTextWaitCursorVisible() &&
                retail.sourceTextWaitCursorOn(),
            "next TXPAUSE did not retain the global ON CURSW state");
    (void)retail.pumpFrameAt(40, 10000);
    require(retail.sourceTextWaitCursorVisible() &&
                retail.sourceTextWaitCursorOn(),
            "second MSWWAT call toggled before its 20-tick interval");
    (void)retail.pumpFrameAt(41, 10000);
    require(retail.sourceTextWaitCursorVisible() &&
                !retail.sourceTextWaitCursorOn(),
            "second MSWWAT call did not toggle persistent CURSW after 20 ticks");
    require(retail.setHostMouseButtonsAt(true, false, 42),
            "second MSWWAT button press was not consumed");
    require(retail.session().runtime().variable("DONE") == 1,
            "second TXPAUSE did not resume after a source button press");
}

void testTextPageClearWithHeldMouse() {
    Fixture fixture;
    fixture.writeScript("TXOPEN(11)\r\n"
                        "\x82\xa0\r\n@P@C\r\n"
                        "\x82\xa2\r\n@P\r\nDONE=1");
    pm2::RetailSession retail(fixture.root);
    retail.session().setInteractive(true);
    retail.session().start("F1PT.GNX");
    retail.enterRetailPresentation();
    (void)retail.advanceAt(0, 10000);
    const auto page = [&]() { return retail.view().text.wids[11].text; };
    require(retail.view().pendingNative == "TXPAUSE" &&
                page().find("\x82\xa0") != std::string::npos,
            "first guardian-style page did not pause");
    require(retail.setHostMouseButtonsAt(true, false, 1),
            "first click did not resume guardian-style text");
    require(retail.view().pendingNative == "TXPAUSE" &&
                page().find("\x82\xa2") != std::string::npos &&
                page().find("\x82\xa0") == std::string::npos,
            "@P@C did not clear page one before page two");
    (void)retail.pumpFrameAt(60, 10000);
    require(retail.session().runtime().variable("DONE") == 0,
            "held button bypassed the second pause during the 60-tick mask");
    (void)retail.pumpFrameAt(61, 10000);
    require(retail.session().runtime().variable("DONE") == 1,
            "held button did not repeat after the source delay");
}

void testMswwatDiskErrorWaitStartsReleasedAndReturnsOnPress() {
    Fixture fixture;
    writeSolidPt1Rect(fixture.root, "UNDER.PT1", 48U, 3U, 2U);
    fixture.writeScript(
        "PTBK(0)\r\nPTLD(\"UNDER\")\r\nPTX(16,232,0)\r\n"
        "PTLD(\"MISSING\")\r\n"
        "MISSING_FLAG=FLAGERROR\r\n"
        "MISSING_ERROR=PM2_PT_LAST_ERROR\r\n"
        "PTBK(24)\r\nPTF(0,0,0)\r\nBANK24_ERROR=PM2_PT_LAST_ERROR\r\n"
        "PTBK(0)\r\nDONE=1");
    pm2::RetailSession retail(fixture.root);
    retail.session().setInteractive(true);
    retail.session().start("F1PT.GNX");
    retail.enterRetailPresentation();
    (void)retail.advanceAt(0, 10000);
    require(retail.view().pendingNative == "PTLD" &&
                retail.view().pendingHostWait ==
                    pm2::PendingHostWaitKind::UserAck &&
                retail.sourceTextWaitCursorVisible(),
            "missing source PTLD did not enter WIDDISK's released-button MSWWAT wait");
    require(retail.session().runtime().variable("PM2_WIDDISK_BACKUP_ACTIVE") == 1 &&
                retail.session().runtime().variable("PM2_PT_CAPTURE_RECORD") == 0,
            "WIDDISK did not capture its bank-24 underlay");
    require(retail.sourceTextWaitCursorOrigin() == std::pair{38, 225},
            "WIDDISK wait cursor did not use the default source disk-window anchor");
    require(!retail.sourceTextWaitCursorOn(),
            "WIDDISK MSWWAT did not preserve the initial OFF CURSW phase");

    // Render the actual yielded PTLD path through the production source-page
    // renderer. WIDDISK's transient error frame/text/path is separate from
    // the DSKTOOL save/load modal and must disappear after the wait resumes.
    require(retail.view().sourceDiskErrorWindowOpen &&
                retail.view().sourceDiskErrorFilename == "MISSING.PT1",
            "source WIDDISK did not retain the PAT_FLNSET filename");
    pm2::Pc98GlyphAtlas errorGlyphs;
    addSolidTestGlyphs(errorGlyphs, "SYSTEM ERROR");
    addSolidTestGlyphs(errorGlyphs,
        "\203\164\203\100\203\103\203\213\202\252\214\251\202\302\202\251\202\350\202\334\202\271\202\361");
    pm2::PM2Renderer renderer(pm2::Pc98HostLayout::retail640x480(),
                              &errorGlyphs);
    auto errorView = retail.view();
    errorView.palette.tables[0] = pm2::pc98ResidentPaletteBank()[15];
    errorView.background.active = true;
    errorView.background.width = 640;
    errorView.background.height = 400;
    require(errorView.background.indexedPixels.size() == 640U * 400U &&
                errorView.background.alpha.size() == 640U * 400U,
            "source PTX underlay was not retained on the write page");
    const auto underlayAt = [&](int x, int y) {
        return errorView.background.indexedPixels[
            static_cast<std::size_t>(y) * 640U + static_cast<std::size_t>(x)];
    };
    require(underlayAt(136, 233) == 2U && underlayAt(503, 233) == 2U &&
                underlayAt(135, 233) == 2U && underlayAt(504, 233) == 2U,
            "PT1 underlay did not span the expected WIDDISK edge boundary");
    auto withoutError = errorView;
    withoutError.pendingNative.clear();
    withoutError.pendingHostWait = pm2::PendingHostWaitKind::None;
    withoutError.sourceDiskErrorWindowOpen = false;
    pm2::Image baseFrame;
    pm2::Image errorFrame;
    std::string renderError;
    require(renderer.render(retail.screenContext(), pm2::SceneId::RetailBoot,
                            &withoutError, baseFrame, renderError),
            "could not render disk-error underlay: " + renderError);
    require(renderer.render(retail.screenContext(), pm2::SceneId::RetailBoot,
                            &errorView, errorFrame, renderError),
            "could not render source WIDDISK error window: " + renderError);
    auto pathlessErrorView = errorView;
    pathlessErrorView.sourceDiskErrorFilename.clear();
    pm2::Image pathlessErrorFrame;
    require(renderer.render(retail.screenContext(), pm2::SceneId::RetailBoot,
                            &pathlessErrorView, pathlessErrorFrame, renderError),
            "could not render WIDDISK error frame without filename: " +
                renderError);
    std::size_t pathPixelsChecked = 0U;
    for (std::size_t characterIndex = 0U;
         characterIndex < errorView.sourceDiskErrorFilename.size();
         ++characterIndex) {
        const auto rows = pm2::pc98MitAsciiRows8x8(
            static_cast<unsigned char>(
                errorView.sourceDiskErrorFilename[characterIndex]));
        require(!rows.empty(),
                "WIDDISK filename regression contains a non-MINTXT byte");
        for (int row = 0; row < 8; ++row) {
            for (int column = 0; column < 8; ++column) {
                const int x = 19 * 8 + static_cast<int>(characterIndex) * 8 +
                              column;
                const int y = 175 + 46 + row;
                const auto offset = framePixelOffset(pathlessErrorFrame, x, y);
                const bool changed = !std::equal(
                    pathlessErrorFrame.pixels.begin() +
                        static_cast<std::ptrdiff_t>(offset),
                    pathlessErrorFrame.pixels.begin() +
                        static_cast<std::ptrdiff_t>(offset + 4U),
                    errorFrame.pixels.begin() +
                        static_cast<std::ptrdiff_t>(offset));
                const bool expected =
                    (rows[static_cast<std::size_t>(row)] &
                     (0x80U >> column)) != 0U;
                require(changed == expected,
                        "WIDDISK_PATH glyph pixel differs from the MINTXT bit row");
                ++pathPixelsChecked;
            }
        }
    }
    require(pathPixelsChecked == 11U * 8U * 8U,
            "WIDDISK_PATH did not compare all 11 filename glyph cells");
    const auto changedAt = [&](int x, int y) {
        const auto offset = framePixelOffset(baseFrame, x, y);
        return !std::equal(baseFrame.pixels.begin() +
                               static_cast<std::ptrdiff_t>(offset),
                           baseFrame.pixels.begin() +
                               static_cast<std::ptrdiff_t>(offset + 4U),
                           errorFrame.pixels.begin() +
                               static_cast<std::ptrdiff_t>(offset));
    };
    require(changedAt(137, 176),
            "WID_FLAME_DISK source bevel was not composed on the live page");
    require(changedAt(152, 181) && changedAt(152, 201),
            "DSKWID system/file-not-found messages were not rasterized");
    require(changedAt(152, 221),
            "WIDDISK_PATH 8x8 filename did not appear at the source path row");
    require(changedAt(137, 229) && changedAt(137, 230) &&
                changedAt(137, 231) && changedAt(137, 232) &&
                !changedAt(137, 233),
            "WID_GAWA lower bevel must end inside the saved y=175..232 rectangle");
    (void)retail.pumpFrameAt(19, 10000);
    require(retail.sourceTextWaitCursorVisible() &&
                !retail.sourceTextWaitCursorOn(),
            "WIDDISK MSWWAT toggled before 20 V-SYNC ticks");
    (void)retail.pumpFrameAt(20, 10000);
    require(retail.sourceTextWaitCursorVisible() &&
                retail.sourceTextWaitCursorOn(),
            "WIDDISK MSWWAT did not toggle at the 20-tick boundary");
    require(retail.setHostMouseButtonsAt(true, false, 21),
            "pressing one source button did not resume the failed PTLD");
    require(retail.view().pendingNative != "PTLD" &&
                !retail.sourceTextWaitCursorVisible() &&
                retail.session().runtime().variable("MISSING_FLAG") == 120 &&
                retail.session().runtime().variable("MISSING_ERROR") == 120 &&
                retail.session().runtime().variable("DONE") == 1,
            "disk error wait did not return the original PTLD error and continue");
    require(retail.session().runtime().variable("BANK24_ERROR") == 0 &&
                retail.session().runtime().variable("PM2_WIDDISK_BACKUP_ACTIVE") == 0,
            "WIDDISK bank-24 record did not survive close for a source PTF read");
    pm2::Image resumedFrame;
    auto resumedView = retail.view();
    resumedView.palette.tables[0] = errorView.palette.tables[0];
    require(renderer.render(retail.screenContext(), pm2::SceneId::RetailBoot,
                            &resumedView, resumedFrame, renderError),
            "could not render page after the source error window closed");
    require(resumedFrame.pixels == baseFrame.pixels,
            "WIDCLOSE did not restore the complete saved error-window rectangle");
    require(resumedView.background.indexedPixels ==
                errorView.background.indexedPixels,
            "held-button close changed the underlying indexed write page");

    Fixture pressedButtonFixture;
    writeSolidPt1Rect(pressedButtonFixture.root, "UNDER.PT1", 48U, 3U, 2U);
    pressedButtonFixture.writeScript(
        "PTBK(0)\r\nPTLD(\"UNDER\")\r\nPTX(16,232,0)\r\n"
        "PTLD(\"MISSING\")\r\nMISSING_FLAG=FLAGERROR\r\nDONE=1");
    pm2::RetailSession pressedButton(pressedButtonFixture.root);
    pressedButton.session().setInteractive(true);
    pressedButton.session().start("F1PT.GNX");
    pressedButton.enterRetailPresentation();
    pressedButton.session().setHostMouseButtons(true, false);
    (void)pressedButton.advanceAt(0, 10000);
    require(pressedButton.view().pendingHostWait ==
                pm2::PendingHostWaitKind::None &&
                pressedButton.session().runtime().variable("MISSING_FLAG") == 120 &&
                pressedButton.session().runtime().variable("DONE") == 1,
            "WIDDISK error path waited despite a source button already being on");
    const auto pressedView = pressedButton.view();
    require(pressedView.background.indexedPixels[233U * 640U + 136U] == 2U &&
                pressedView.background.indexedPixels[233U * 640U + 503U] == 2U &&
                pressedView.background.indexedPixels[233U * 640U + 135U] == 2U &&
                pressedView.background.indexedPixels[233U * 640U + 504U] == 2U &&
                pressedView.background.indexedPixels[232U * 640U + 136U] == 2U &&
                pressedView.background.indexedPixels[234U * 640U + 136U] == 2U,
            "synchronous WIDCLOSE changed the underlay outside its saved rectangle");
}

void testMouseReadCallbacksUseSourceActiveLowBits() {
    const auto runRead = [](std::string_view source,
                            std::string_view expectedNative) {
        Fixture fixture;
        fixture.writeScript(std::string(source) + "\r\nDONE=1");
        pm2::RetailSession retail(fixture.root);
        retail.session().setInteractive(true);
        retail.session().start("F1PT.GNX");
        retail.session().setHostMouseButtons(true, false);
        (void)retail.advanceAt(0, 10000);
        const auto& result = retail.session().lastResult();
        require(result.nativeCall && result.nativeCall->name == expectedNative,
                std::string(expectedNative) + " native trace was not recorded");
        require(result.nativeCall->abi.dx == 0x0001,
                std::string(expectedNative) +
                    " did not return DH=0 for pressed left and DL=1 for released right (DX=" +
                    std::to_string(result.nativeCall->abi.dx) + ")");
        require(result.nativeCall->abi.ax == 400 &&
                    result.nativeCall->abi.bx == 250,
                std::string(expectedNative) +
                    " did not preserve the source mouse coordinate registers");
    };
    runRead("MUSRED", "MUSRED");
    runRead("MUSWRD", "MUSWRD");
    runRead("MUSAREA(0,0,639,399)", "MUSAREA");

    Fixture latchedFixture;
    latchedFixture.writeScript(
        "MUSSHT\r\nSNAP_FIRST=DX\r\nMUSSHT\r\nDONE=1");
    pm2::RetailSession latched(latchedFixture.root);
    latched.session().setInteractive(true);
    latched.session().start("F1PT.GNX");
    latched.session().setHostMouseButtons(true, false);
    (void)latched.advanceAt(0, 10000);
    const auto& latchedResult = latched.session().lastResult();
    require(latched.session().runtime().variable("SNAP_FIRST") == 0x0001,
            "first MUSSHT did not return the latched active-low press");
    require(latchedResult.nativeCall &&
                latchedResult.nativeCall->name == "MUSSHT" &&
                latchedResult.nativeCall->abi.dx == 0x0101,
            "same-tick MUSSHT did not suppress the repeated button sample");

    Fixture setButtonsFixture;
    setButtonsFixture.writeScript("MUSRED\r\nMUSSTB\r\nDONE=1");
    pm2::RetailSession setButtons(setButtonsFixture.root);
    setButtons.session().setInteractive(true);
    setButtons.session().start("F1PT.GNX");
    setButtons.session().setHostMouseButtons(true, false);
    (void)setButtons.advanceAt(0, 10000);
    const auto& buttonState = setButtons.session().hostMouseState();
    require(buttonState.keyboardLeftDown && !buttonState.keyboardRightDown,
            "MUSSTB did not interpret DH=0/DL=1 as left pressed/right released");
}

void testMouseDirectionAndExplicitMask() {
    pm2::Pc98HostInput input;
    input.setPhysicalMousePosition(403, 247);
    require(input.mouseState().directionX == 1 && input.mouseState().directionY == -1,
            "mouse direction failed first sample");
    input.setPhysicalMousePosition(400, 250);
    require(input.mouseState().directionX == 0 && input.mouseState().directionY == 0,
            "opposite sample must cancel accumulated direction before reversing");
    input.setPhysicalMousePosition(397, 253);
    require(input.mouseState().directionX == -1 && input.mouseState().directionY == 1,
            "second opposite sample must reverse direction");
    input.setMouseCoordinates(100, 100);
    input.clearMouseDirection();
    input.setPhysicalMousePosition(101, 99);
    require(input.mouseState().directionX == 0 && input.mouseState().directionY == 0,
            "MUSDSP must reset the previous sample as well as direction");
    input.setMouseArea(0, 0, 101, 99);
    input.setPhysicalMousePosition(105, 103);
    require(input.mouseState().x == 101 && input.mouseState().y == 99 &&
                input.mouseState().directionX == 1 && input.mouseState().directionY == 1,
            "direction must be calculated before the coordinate clamp");
    input.setKeyboardMouseEnabled(false);
    input.setKeyboardMouseButtons(true, false);
    input.setKeyPressed(pm2::Pc98HostKey::X, true);
    input.advanceSourceTick();
    require(input.mouseState().keyboardLeftDown && !input.mouseState().keyboardRightDown,
            "disabled KEYMUS must not erase explicit MUSSTB mask");
    input.setKeyboardMouseEnabled(true);
    require(!input.mouseState().keyboardLeftDown && !input.mouseState().keyboardRightDown,
            "KEYHLT ON must clear current mask");
    require(input.readLatchedMouseButtons().leftDown,
            "KEYHLT release must preserve one-shot press latch");

    Fixture fixture;
    fixture.writeScript("KEYHLT(0)\r\nDX=1  \r\nMUSSTB\r\nMUSRED\r\nMASK=DX\r\nMUSDSP\r\nMX=AX\r\nMY=BX\r\nDONE=1");
    pm2::RetailSession retail(fixture.root);
    retail.session().setInteractive(true);
    retail.session().start("F1PT.GNX");
    (void)retail.advanceAt(0, 10000);
    const auto& vm = retail.session().runtime();
    require(vm.variable("MASK") == 1 && vm.variable("MX") == 400 &&
                vm.variable("MY") == 250 && vm.variable("DONE") == 1,
            "MUSSTB or MUSDSP register contract failed");
}

void testKeyboardLocateAndReturnRegisters() {
    using Key = pm2::Pc98HostKey;
    pm2::Pc98HostInput input;
    input.setKeyPressed(Key::ArrowRight, true);
    input.setKeyPressed(Key::Enter, true);
    require(input.mouseState().keyboardLeftDown, "initial host button edge missing");
    input.setKeyboardMouseEnabled(false);
    input.setKeyboardMouseEnabled(true);
    require(input.readKeyReturn().returnKey == 1 && input.keyTrigger(),
            "KEYHLT must not erase raw matrix");
    input.advanceSourceTick(); input.advanceSourceTick();
    require(input.mouseState().x == 400 && !input.mouseState().keyboardLeftDown,
            "KEYMUS must not recreate KEY_LOCATE state without key IRQ");
    input.setKeyPressed(Key::LeftShift, true);
    input.advanceSourceTick(); input.advanceSourceTick();
    require(input.mouseState().x == 416 && input.mouseState().keyboardLeftDown,
            "new key event must regenerate direction/buttons, including shift speed");
    input.clearKeys();
    input.setKeyPressed(Key::LeftShift, true);
    input.setKeyPressed(Key::Stop, true);
    require(!input.keyTrigger(), "KEYTRG must exclude bits 6 and 7");
    input.setKeyPressed(Key::Numpad0, true);
    input.setKeyPressed(Key::Digit9, true);
    input.setKeyPressed(Key::Escape, true);
    input.setKeyPressed(Key::Home, true);
    input.setKeyPressed(Key::Help, true);
    require(input.readKeyTen().number == 0 && input.readKeyTen().special == 1,
            "KEYTEN source keypad and HELP priority");
    require(input.readKeyReturn().returnKey == 2 && input.readKeyReturn().functionKey == 1,
            "KEYRET zero and HELP priority");
    input.setKeyPressed(Key::Enter, true);
    require(input.readKeyReturn().returnKey == 1, "KEYRET return priority");

    // PC-98 scan codes from NP2kai sdl/kbtrans.c; the original game's
    // V98KEYBO transposes scan-code nibbles into the 16-byte KYTBLS.
    constexpr std::array<Key,10> row{Key::Digit0,Key::Digit1,Key::Digit2,
        Key::Digit3,Key::Digit4,Key::Digit5,Key::Digit6,Key::Digit7,Key::Digit8,Key::Digit9};
    constexpr std::array<Key,10> pad{Key::Numpad0,Key::Numpad1,Key::Numpad2,
        Key::Numpad3,Key::Numpad4,Key::Numpad5,Key::Numpad6,Key::Numpad7,Key::Numpad8,Key::Numpad9};
    constexpr std::array<int,10> padCode{0x4e,0x4a,0x4b,0x4c,0x46,0x47,0x48,0x42,0x43,0x44};
    for(int i=0;i<10;++i) {
        for(const auto [k,code] : {std::pair{row[i], i==0?0x0a:i},std::pair{pad[i],padCode[i]}}) {
            input.clearKeys(); input.setKeyPressed(k,true);
            std::array<std::uint8_t,16> expected{};
            expected[code&15]=1U<<(code>>4);
            require(input.keyTable()==expected && input.readKeyTen().number==i,
                "physical numeric key code / KEYTEN mismatch");
        }
    }
    input.clearKeys(); input.setKeyPressed(Key::MainPlus,true);
    require(input.keyTable()[6]==0x04 && input.readKeyTen().special==3,"main plus scan code");
    input.clearKeys(); input.setKeyPressed(Key::NumpadPlus,true);
    require(input.keyTable()[9]==0x10 && input.readKeyTen().special==3,"keypad plus scan code");

    Fixture fixture;
    fixture.writeScript("KEYTRG\r\nTR=AX\r\nBI=BX\r\nCO=CX\r\nKEYHLT(0)\r\nHD=DX\r\nKEYOFW\r\nBO=BX\r\nCF=CX\r\nDF=DX\r\nDONE=1");
    pm2::RetailSession retail(fixture.root);
    retail.session().setInteractive(true);
    retail.session().start("F1PT.GNX");
    (void)retail.advanceAt(0, 10000);
    const auto& vm = retail.session().runtime();
    require(vm.variable("TR") == -1 && vm.variable("BI") == 16 && vm.variable("CO") == 0 &&
                vm.variable("HD") == 0x0101 && vm.variable("BO") == 16 &&
                vm.variable("CF") == 0 && vm.variable("DF") == 1 && vm.variable("DONE") == 1,
            "empty keyboard scan register contract");

    Fixture held;
    held.writeScript("KEYTRG\r\nTR=AX\r\nBI=BX\r\nCO=CX\r\nDONE=1");
    pm2::RetailSession active(held.root);
    active.session().setInteractive(true);
    active.session().start("F1PT.GNX");
    active.session().setHostKeyPressed(Key::Z, true);
    (void)active.advanceAt(0, 10000);
    const auto& heldVm = active.session().runtime();
    require(heldVm.variable("TR") == 1 && heldVm.variable("BI") == 9 &&
                heldVm.variable("CO") == 7 && heldVm.variable("DONE") == 1,
            "KEYTRG must return first matrix index and remaining LOOP counter");
}

void testMouseButtonDebounceBoundary() {
    pm2::Pc98HostInput input;
    const pm2::Pc98MouseButtons pressed{true, false};
    const auto first = input.delayMouseButtons(pressed);
    require(first.leftDown && !first.rightDown,
            "first changed mouse-button sample was not returned immediately");
    for (int tick = 0; tick < 59; ++tick) input.advanceSourceTick();
    const auto beforeBoundary = input.delayMouseButtons(pressed);
    require(!beforeBoundary.leftDown && !beforeBoundary.rightDown,
            "mouse-button debounce returned the held state before 60 source ticks");
    input.advanceSourceTick();
    const auto atBoundary = input.delayMouseButtons(pressed);
    require(atBoundary.leftDown && !atBoundary.rightDown,
            "mouse-button debounce did not return the held state at 60 source ticks");
}

void testDiskErrorKeepsPtlaBankAndEarlierRecord() {
    Fixture fixture;
    writeSolidPt1Rect(fixture.root, "UNDER.PT1", 48U, 3U, 2U);
    fixture.writeScript(
        "PTBK(13)\r\nPTLD(\"UNDER\")\r\nPTX(16,232,0)\r\n"
        "PTLA(\"MISSING\")\r\n"
        "LOAD_FLAG=FLAGERROR\r\nLOAD_ERROR=PM2_PT_LAST_ERROR\r\n"
        "BANK_AFTER_ERROR=PM2_PTBK_BANK\r\n"
        "PTX(0,0,0)\r\nRESTORE_ERROR=PM2_PT_LAST_ERROR\r\n"
        "BANK_AFTER_PUT=PM2_PTBK_BANK\r\nDONE=1");
    pm2::RetailSession retail(fixture.root);
    retail.session().setInteractive(true);
    retail.session().start("F1PT.GNX");
    retail.enterRetailPresentation();
    (void)retail.advanceAt(0, 10000);
    require(retail.view().pendingNative == "PTLA" &&
                retail.view().sourceDiskErrorWindowOpen,
            "failed PTLA did not enter the WIDDISK error-window path");
    require(retail.session().runtime().variable("PM2_PTBK_BANK") == 13,
            "WIDOPEN changed the selected source pattern bank before close");
    require(retail.setHostMouseButtonsAt(true, false, 21),
            "pressing one button did not resume the failed PTLA");
    const auto& vm = retail.session().runtime();
    require(vm.variable("LOAD_FLAG") == 120 &&
                vm.variable("LOAD_ERROR") == 120 &&
                vm.variable("DONE") == 1,
            "PTLA disk error did not return to the following source statements");
    require(vm.variable("BANK_AFTER_ERROR") == 13 &&
                vm.variable("BANK_AFTER_PUT") == 13,
            "WIDCLOSE failed to preserve the selected PT1 bank");
    require(retail.session().videoState().legacyWritePage().selectedBank == 13,
            "PTX after WIDCLOSE did not leave the source bank selected");
    const auto& pixels = retail.session().videoState().legacyWritePage().indexedPixels;
    require(pixels[1U * 640U + 8U] == 2U &&
                pixels[232U * 640U + 136U] == 2U,
            "failed PTLA did not preserve record zero for a later PTX put");
}

void testTimer2AdvancesWithoutStatusPoll() {
    Fixture fixture;
    fixture.writeScript("TIMER2(60)\r\nWAITU\r\nDONE=1");
    pm2::RetailSession retail(fixture.root);
    retail.session().setInteractive(true);
    retail.session().start("F1PT.GNX");
    (void)retail.advanceAt(0);
    retail.session().setHostTick60(17);
    require(retail.session().runtime().variable("PM2_TIMER2_REMAINING") == 43,
            "timer2 remained stale without TMCHK2");
    retail.session().setHostTick60(17);
    require(retail.session().runtime().variable("PM2_TIMER2_REMAINING") == 43,
            "same source tick decremented timer2 twice");
    retail.session().setHostTick60(60);
    require(retail.session().runtime().variable("PM2_TIMER2_REMAINING") == 0 &&
            retail.session().runtime().variable("PM2_TIMER2_ACTIVE") == 0,
            "timer2 failed to expire at source deadline");
}

void testTimerWordAndStrictWait() {
    Fixture fixture;
    fixture.writeScript("TIMER1(60)\r\nWAIT1\r\nTIMER2(2)\r\nWAIT2\r\nDONE=1");
    pm2::RetailSession retail(fixture.root);
    auto& session = retail.session();
    session.start("F1PT.GNX");
    session.setHostTick60(100);
    auto result = session.step(10000);
    require(result.nativeCall && result.nativeCall->name == "WAIT1" &&
            result.nativeCall->abi.yield, "WAIT1 did not suspend");
    // Legacy visual callers may set only the remaining word.
    session.setHostNumericVariable("PM2_TIMER1_ACTIVE", 0);
    session.setHostTick60(110);
    session.setHostTick60(105); // stale clock sample cannot rewind origin
    session.setHostTick60(110);
    require(session.runtime().variable("PM2_TIMER1_REMAINING") == 50,
            "nonzero timer word must count down independent of ACTIVE/stale clock");
    require(session.resumeHostWait("WAIT1"), "could not request WAIT1 resume");
    result = session.step(10000);
    require(result.nativeCall && result.nativeCall->name == "WAIT1" &&
            result.nativeCall->abi.yield &&
            session.runtime().variable("PM2_TIMER1_REMAINING") == 50,
            "premature resume incorrectly canceled source WAIT1");
    session.setHostTick60(160);
    result = session.step(10000);
    require(result.nativeCall && result.nativeCall->name == "WAIT2" &&
            result.nativeCall->abi.yield, "WAIT2 did not suspend after WAIT1 expired");
    require(session.resumeHostWait("WAIT2"), "could not request WAIT2 resume");
    result = session.step(10000);
    require(result.nativeCall && result.nativeCall->name == "WAIT2" &&
            result.nativeCall->abi.yield, "premature resume canceled WAIT2");
    session.setHostTick60(162);
    (void)session.step(10000);
    require(session.runtime().variable("DONE") == 1, "WAIT2 deadline failed");
}

void testRegisterBankAndIrqOrder(){
    using E = pm2::Pc98TickEvent;
    pm2::Pc98TickScheduler irq;
    for(std::size_t i=0;i<8;++i) irq.setCounter(i, static_cast<std::uint16_t>(10+i));
    std::array<std::uint8_t,16> keys{};
    keys[4]=0x40;
    irq.setKeyTable(keys);
    irq.setPaletteInterrupt(true);
    irq.establishOrigin(65535);
    const auto& events=irq.advance();
    require(events==std::vector<E>{E::Counters,E::TickIncrement,E::Pmdvrt,E::F3Clear,E::KeyMusic,E::PaletteEffects,E::Intmus},"TMINT event order");
    require(irq.runCounter()==0,"VSYNCR overflow");
    for(std::size_t i=0;i<8;++i)
        require(irq.counter(i)==(i==4||i==7?9+i:0),"F3 register mask");
    keys[4]=0;irq.setKeyTable(keys);irq.setPaletteInterrupt(false);
    for(std::size_t i=0;i<8;++i)irq.setCounter(i,static_cast<std::uint16_t>(20+i));
    irq.setJumpCounter(9);irq.saveValues();
    (void)irq.advance();
    irq.setCounter(7,99);
    const auto monotonic=irq.tick();
    irq.loadValues();
    for(std::size_t i=0;i<7;++i)require(irq.counter(i)==20+i,"TMVLOD restored wrong word");
    require(irq.counter(7)==99&&irq.runCounter()==0&&irq.jumpCounter()==9&&irq.tick()==monotonic,"TMVLOD inclusion/exclusion or monotonic epoch");
    irq.setJumpCounter(2);
    require(irq.advance()==std::vector<E>{E::Counters,E::TickIncrement,E::Jump},"VSYNCJ branch after decrement");
    require(irq.jumpCounter()==1,"VSYNCJ decrement");
    require(irq.advance()==std::vector<E>{E::Counters,E::TickIncrement,E::Pmdvrt,E::KeyMusic,E::Intmus},"PALET_SW gate / jump exit");
    irq.end();auto r=irq.runCounter();require(irq.advance().empty()&&irq.runCounter()==r,"TMVEND must stop IRQ");
    irq.start();require(irq.runCounter()==r,"TMVSRT must not reset VSYNCR");
}
void testHeldF3SourceInterrupt() {
    Fixture fixture;
    fixture.writeScript("TIMER1(60)\r\nWAIT1\r\nFIRST=1\r\n"
                        "TIMER2(60)\r\nWAIT2\r\nSECOND=1\r\n"
                        "TIMER1(60)\r\nPARC(4)\r\nTHIRD=1\r\n"
                        "WAITU\r\nDONE=1");
    pm2::RetailSession retail(fixture.root);
    auto& session = retail.session();
    session.start("F1PT.GNX"); retail.enterRetailPresentation();
    (void)retail.advanceAt(0);
    auto& vm = session.runtime();
    session.setHostNumericVariable("PM2_MUSHA_SHIFT_WAIT", 12);
    (void)retail.setHostKeyPressedAt(pm2::Pc98HostKey::F3, true, 0);
    // V98KEYBO KEYINT_EXIT clears the armed timers on the keyboard IRQ.
    require(vm.variable("FIRST") == 0 && vm.variable("PM2_TIMER1_REMAINING") == 0,
            "F3 keyboard IRQ must clear the timer without resuming the VM");
    (void)retail.pumpFrameAt(1);
    require(vm.variable("FIRST") == 1 && vm.variable("SECOND") == 0 &&
            vm.variable("PM2_TIMER2_REMAINING") == 60,
            "first IRQ must clear only already armed timers");
    (void)retail.pumpFrameAt(1);
    require(vm.variable("SECOND") == 0, "duplicate host tick fabricated IRQ");
    (void)retail.pumpFrameAt(2);
    require(vm.variable("SECOND") == 1 && vm.variable("THIRD") == 0,
            "second IRQ failed to release WAIT2");
    (void)retail.pumpFrameAt(3);
    require(vm.variable("THIRD") == 1 && vm.variable("PM2_MUSHA_SHIFT_WAIT") == 9,
            "PARC(4) or independent field timer mismatch");
    requireWaiting(retail, "F3 reached explicit acknowledgement");
    (void)retail.pumpFrameAt(4);
    require(vm.variable("DONE") == 0, "F3 bypassed acknowledgement");

    Fixture release;
    release.writeScript("TIMER1(60)\r\nWAIT1\r\nTIMER2(60)\r\nWAIT2\r\nDONE=1");
    pm2::RetailSession stopped(release.root);
    stopped.session().start("F1PT.GNX"); stopped.enterRetailPresentation();
    (void)stopped.advanceAt(0);
    (void)stopped.setHostKeyPressedAt(pm2::Pc98HostKey::F3, true, 0);
    (void)stopped.setHostKeyPressedAt(pm2::Pc98HostKey::F3, false, 1);
    (void)stopped.pumpFrameAt(1);
    require(stopped.session().runtime().variable("PM2_TIMER2_REMAINING") == 60,
            "release lost earlier IRQ clear or cleared new timer");
    (void)stopped.pumpFrameAt(60);
    require(stopped.session().runtime().variable("DONE") == 0, "timer expired early");
    (void)stopped.pumpFrameAt(61);
    require(stopped.session().runtime().variable("DONE") == 1, "normal timer did not resume");
}

void testF3SynchronousFade() {
    Fixture fixture;
    fixture.writeScript("PALET_SET(0)\r\nTIMER1(180)\r\nEFC(1)\r\nDONE=1");
    pm2::RetailSession retail(fixture.root);
    auto& session = retail.session();
    session.start("F1PT.GNX"); retail.enterRetailPresentation();
    (void)retail.advanceAt(0);
    (void)retail.setHostKeyPressedAt(pm2::Pc98HostKey::F3, true, 0);
    for (unsigned tick = 1; tick <= 21; ++tick) {
        (void)retail.pumpFrameAt(tick);
        if (tick < 21) require(session.runtime().variable("DONE") == 0, "fade skipped a phase");
    }
    require(session.runtime().variable("DONE") == 1, "F3 failed to clear synchronous DSPWAIT");
}

void testTextVsyncDoesNotConsumeBasicTimer1() {
    Fixture fixture;
    fixture.writeScript("TXOPEN(5)\r\nTIMER1(200)\r\nTXF(7,2)\r\n"
                        "TXT(\"AB\")\r\nTXF(7,0)\r\n@T\r\nDONE=1");
    pm2::RetailSession retail(fixture.root);
    auto& session = retail.session();
    session.setInteractive(true);
    session.start("F1PT.GNX");
    retail.enterRetailPresentation();
    (void)retail.advanceAt(0, 10000);
    auto& vm = session.runtime();
    require(retail.view().pendingNative == "TXT" &&
                retail.view().pendingWaitTicks == 2 &&
                vm.variable("PM2_TIMER1_REMAINING") == 200 &&
                vm.variable("PM2_VSYNC_MAIN_REMAINING") == 2 &&
                vm.variable("PM2_TX_RENDER_OFFSET") == 1,
            "CHARPUT must use VSYNCC and preserve BASIC TIMER1");
    require(session.resumeHostWait("TXT"), "missing typewriter continuation");
    (void)session.step(10000);
    require(vm.variable("PM2_TX_RENDER_OFFSET") == 1 &&
                vm.variable("PM2_VSYNC_MAIN_REMAINING") == 2,
            "premature typewriter continuation bypassed the source timer");
    (void)retail.pumpFrameAt(2, 10000);
    require(vm.variable("PM2_TX_RENDER_OFFSET") == 2 &&
                vm.variable("PM2_TIMER1_REMAINING") == 198,
            "second glyph did not preserve independent TIMER1");
    (void)retail.pumpFrameAt(4, 10000);
    require(retail.view().pendingNative == "__PM2_TEXT_TIMER" &&
                retail.view().pendingWaitTicks == 62 &&
                vm.variable("PM2_VSYNC_MAIN_REMAINING") == 62 &&
                vm.variable("PM2_TIMER1_REMAINING") == 196,
            "@T must wait 60 plus two shown bytes on VSYNCC");
    require(session.resumeHostWait("__PM2_TEXT_TIMER"), "missing @T continuation");
    (void)session.step(10000);
    require(vm.variable("DONE") == 0 && vm.variable("PM2_VSYNC_MAIN_REMAINING") == 62,
            "premature @T resume consumed the source timer");
    (void)retail.pumpFrameAt(66, 10000);
    require(vm.variable("DONE") == 1 && vm.variable("PM2_TIMER1_REMAINING") == 134,
            "@T completion cleared or restarted TIMER1");
}

// PLTEFC DSPWAIT -> TMVWAT (VSYNCC), distinct from TIMER1/WAIT1 (VSYNC2).
void testFadeVsyncPreservesBasicDeadline() {
    Fixture fixture;
    fixture.writeScript("PALET_SET(0)\r\nTIMER1(180)\r\nEFC(1)\r\nEFC(16)\r\nWAIT1\r\nDONE=1");
    pm2::RetailSession retail(fixture.root);
    auto& session = retail.session();
    session.start("F1PT.GNX");
    retail.enterRetailPresentation();
    (void)retail.advanceAt(0);
    const auto& vm = session.runtime();
    require(retail.view().pendingNative == "EFC" && retail.view().pendingWaitTicks == 2 &&
            vm.variable("PM2_TIMER1_REMAINING") == 180 &&
            vm.variable("PM2_VSYNC_MAIN_REMAINING") == 2,
            "DSPWAIT overwrote BASIC TIMER1");
    for (unsigned tick = 1; tick <= 42; ++tick) {
        (void)retail.pumpFrameAt(tick);
        require(vm.variable("PM2_TIMER1_REMAINING") == 180 - int(tick),
                "fade changed BASIC deadline at tick " + std::to_string(tick));
        if (tick < 42) require(retail.view().pendingNative == "EFC", "fade completed too early");
    }
    require(retail.view().pendingNative == "WAIT1" && retail.view().pendingWaitTicks == 138,
            "source fade must complete at 42 ticks, then WAIT1 for remaining 138: " + retail.view().pendingNative + " ticks=" + std::to_string(retail.view().pendingWaitTicks) + " detail=" + retail.progress().detail);
    (void)retail.pumpFrameAt(179);
    require(vm.variable("DONE") == 0, "BASIC timer expired early");
    (void)retail.pumpFrameAt(180);
    require(vm.variable("DONE") == 1, "BASIC timer did not finish at tick 180");
}

// WID_FLAME_TOUR_NAME uses BASE_FLAME with four bottom bands at Y+20.
void testTournamentNameFrameBottom() {
    Fixture fixture;
    fixture.writeScript(".ENTRANT=\"A\"\r\nWWTOUR(1)\r\nCX=ENTRANT\r\n"
                        "WWTOUR(3,1)\r\nWWTOUR(5,1)\r\nWWTOUR(8,1,1,1)\r\n"
                        "CX=ENTRANT\r\nWWTOUR(3,2)\r\nTXPAUSE");
    pm2::RetailSession retail(fixture.root);
    pm2::Pc98GlyphAtlas atlas;
    auto& glyph = atlas.glyphs[pm2::kPc98AnkGlyphBase + 'A'];
    glyph = {8, 16, std::vector<std::uint8_t>(8U * 16U)};
    glyph.coverage[2] = 1;
    retail.session().setPc98GlyphAtlas(&atlas);
    retail.session().start("F1PT.GNX");
    retail.enterRetailPresentation();
    (void)retail.advanceAt(0);

    const auto& pixels = retail.view().background.indexedPixels;
    // TR_BOX_X=2 bytes, TR_BOX_Y=16. Sample outside either corner.
    constexpr int x = 16 + 40;
    constexpr int top = 16;
    require(pixels.size() == 640U * 400U, "missing tournament graph page");
    require(pixels[(top + 17) * 640 + x] == 0 &&
            pixels[(top + 18) * 640 + x] == 4,
            "WID_FLAME_TOUR_NAME drew over the checkerboard interior");
    constexpr std::array<int, 4> bands{15, 8, 7, 0};
    for (int line = 0; line < 4; ++line) {
        require(pixels[(top + 20 + line) * 640 + x] == bands[line],
                "WID_FLAME_TOUR_NAME bottom band differs from WID_GAWA_31");
    }
    // NAME_PRINT uses size-zero VTXPOR, which thickens one dot to the left.
    constexpr int nameX = 24;
    constexpr int nameY = 20;
    require(pixels[nameY * 640 + nameX] == 4 &&
            pixels[nameY * 640 + nameX + 1] == 15 &&
            pixels[nameY * 640 + nameX + 2] == 15,
            "WIDTOUR NAME_PRINT did not use VTXPOR small font ink");
    require(pixels[(nameY + 32) * 640 + nameX + 1] == 9,
            "WIDTOUR did not redraw the loser name in color 9");
    // ELE_1_1/ELE_1_2: test the horizontal run, away from write overlap.
    require(pixels[24 * 640 + 208] == 10 && pixels[56 * 640 + 208] == 6,
            "WWTOUR result did not paint the winning and losing bracket lines");
}

// WIDTOUR's four BOXNOT phases each use TMVWAT (VSYNCC).
void testTournamentShockPreservesBasicDeadline() {
    Fixture fixture;
    fixture.writeScript("PALET_SET(0)\r\nWWTOUR(1)\r\nWWTOUR(5,1)\r\n"
                        "WWTOUR(6,1)\r\nTIMER1(20)\r\nWWTOUR(7)\r\n"
                        "WAIT1\r\nDONE=1");
    pm2::RetailSession retail(fixture.root);
    auto& session = retail.session();
    session.start("F1PT.GNX");
    retail.enterRetailPresentation();
    (void)retail.advanceAt(0);
    const auto& vm = session.runtime();
    const auto initialDac = retail.view().palette.committedDisplay;
    const auto inverted = retail.view().background.indexedPixels;
    require(retail.view().pendingNative == "WWTOUR" &&
                retail.view().pendingWaitTicks == 2 &&
                vm.variable("PM2_TIMER1_REMAINING") == 20 &&
                vm.variable("PM2_VSYNC_MAIN_REMAINING") == 2,
            "WWTOUR must wait on VSYNCC and preserve BASIC TIMER1");
    for (unsigned tick = 1; tick <= 8; ++tick) {
        (void)retail.pumpFrameAt(tick);
        const auto& dac = retail.view().palette.committedDisplay;
        require(dac.revision == initialDac.revision &&
                    dac.hardwareColors == initialDac.hardwareColors,
                "WWTOUR BOXNOT changed the DAC during a VRAM inversion");
        require(vm.variable("PM2_TIMER1_REMAINING") == 20 - int(tick),
                "WWTOUR changed the independent BASIC deadline");
        if (tick < 8) {
            require(retail.view().pendingNative == "WWTOUR" &&
                        vm.variable("PM2_TOUR_SHOCK_PHASE") == int(tick / 2 + 1),
                    "WWTOUR phase advanced outside the two-tick cadence");
            require((retail.view().background.indexedPixels == inverted) ==
                        (tick / 2 % 2 == 0),
                    "WWTOUR did not alternate the indexed VRAM pixels");
        }
    }
    require(retail.view().pendingNative == "WAIT1" && retail.view().pendingWaitTicks == 12,
            "WWTOUR did not finish after four two-tick phases");
    (void)retail.pumpFrameAt(20);
    require(vm.variable("DONE") == 1, "BASIC timer missed its original deadline");
}

// INTPLT must be visible at scanout even when WAIT1 prevents VM resumption.
void testInterruptFadeVisibleDuringBasicWait() {
    Fixture fixture;
    fixture.writeScript("PALET_SET(0)\r\nEFC(23)\r\nTIMER1(60)\r\nWAIT1\r\n"
                        "EFC(22)\r\nTIMER1(180)\r\nWAIT1\r\nDONE=1");
    pm2::RetailSession retail(fixture.root);
    auto& session = retail.session();
    session.start("F1PT.GNX");
    retail.enterRetailPresentation();
    (void)retail.advanceAt(0);
    const auto original = retail.view().palette.committedDisplay;
    auto previous = original.revision;
    unsigned visibleChanges = 0;
    for (unsigned tick = 1; tick < 240; ++tick) {
        (void)retail.pumpFrameAt(tick);
        const auto& visible = retail.view().palette.committedDisplay;
        const auto& live = session.livePalette().committedDisplay;
        require(visible.revision == live.revision && visible.colors == live.colors,
                "INTPLT DAC write not visible during WAIT1 at tick " + std::to_string(tick));
        if (visible.revision != previous) ++visibleChanges;
        previous = visible.revision;
        require(session.runtime().variable("DONE") == 0,
                "publishing the DAC advanced BASIC before its deadline");
        if (tick == 60) {
            require(visible.colors[0].r == 255 && visible.colors[0].g == 255 &&
                    visible.colors[0].b == 255, "white endpoint missing");
        }
        if (tick == 102 || tick == 239) {
            require(visible.colors == original.colors, "white-in normal endpoint missing");
        }
    }
    require(visibleChanges >= 40, "interrupt fade phases not individually visible");
    (void)retail.pumpFrameAt(240);
    require(session.runtime().variable("DONE") == 1, "BASIC deadline changed");
}

void testEndingScrollVsyncPreservesBasicDeadline() {
    Fixture fixture;
    fixture.writeScript("PARC(1,\"ENDING.COM\",1,0)\r\nPARC(3,1)\r\nPARC(2,2,DI,ES)\r\n"
                        "EDTX(1)\r\nEDTX(3,\"ABC\")\r\nPARC(2,13,3)\r\n"
                        "PARC(2,9,4,2,2)\r\nPARC(2,10,0,0,40,16)\r\n"
                        "TIMER1(180)\r\nPARC(2,12,3)\r\nWAIT1\r\nDONE=1");
    pm2::RetailSession retail(fixture.root);
    auto& session = retail.session();
    pm2::Pc98GlyphAtlas atlas;
    addSolidTestGlyphs(atlas, "ABC");
    session.setPc98GlyphAtlas(&atlas);
    session.start("F1PT.GNX");
    retail.enterRetailPresentation();
    (void)retail.advanceAt(0);
    const auto& vm = session.runtime();
    require(retail.view().pendingNative == "PARC" && retail.view().pendingWaitTicks == 4 &&
            vm.variable("PM2_ENDING_ANIM_FRAME") == 1 && vm.variable("PM2_TIMER1_REMAINING") == 180,
            "VRMSCROLL overwrote BASIC timer or did not yield");
    require(session.resumeHostWait("PARC"), "missing scroll continuation");
    (void)session.step(10000);
    require(vm.variable("PM2_ENDING_ANIM_FRAME") == 1, "premature resume skipped VRMSCROLL wait");
    (void)retail.pumpFrameAt(4);
    require(vm.variable("PM2_ENDING_ANIM_FRAME") == 2 && vm.variable("PM2_TIMER1_REMAINING") == 176,
            "second scroll frame deadline mismatch");
    (void)retail.pumpFrameAt(8);
    require(retail.view().pendingNative == "WAIT1" && retail.view().pendingWaitTicks == 172,
            "last scroll wait or BASIC deadline lost");
    (void)retail.pumpFrameAt(180);
    require(vm.variable("DONE") == 1, "scroll did not preserve outer wait");
}

void testMswwatSharedCounterAndDiskHeldButton() {
    Fixture fixture;
    fixture.writeScript("TXOPEN(5)\r\nTIMER1(200)\r\nTXPAUSE\r\n"
                        "PTLD(\"MISSING\")\r\nDONE=1");
    pm2::RetailSession retail(fixture.root);
    auto& session = retail.session();
    session.setInteractive(true);
    session.start("F1PT.GNX");
    retail.enterRetailPresentation();
    (void)retail.advanceAt(0, 10000);
    require(session.runtime().variable("PM2_VSYNC_MAIN_REMAINING") == 20,
            "MSWWAT entry did not set shared VSYNCC");
    (void)retail.pumpFrameAt(9, 10000);
    require(session.runtime().variable("PM2_VSYNC_MAIN_REMAINING") == 11,
            "MSWWAT shared timer did not count down");
    require(retail.setHostMouseButtonsAt(true, false, 10), "text press not consumed");
    require(retail.view().pendingNative == "PTLD" &&
                retail.sourceTextWaitCursorVisible() &&
                session.runtime().variable("PM2_VSYNC_MAIN_REMAINING") == 20,
            "held masked text button skipped disk MSWWAT");
    (void)retail.pumpFrameAt(69, 10000);
    require(session.runtime().variable("DONE") == 0,
            "disk wait accepted held input before delay expired");
    (void)retail.pumpFrameAt(70, 10000);
    require(session.runtime().variable("DONE") == 1 &&
                session.runtime().variable("PM2_TIMER1_REMAINING") == 130 &&
                session.runtime().variable("PM2_VSYNC_MAIN_REMAINING") == 20,
            "disk acknowledgement must preserve BASIC timer and residual VSYNCC");
}

void testAudioCheckpointConsumerReinitializesMidi() {
    struct RecordingAudio final : pm2::AudioService {
        std::vector<std::string> events;
        void playMusic(const std::string& name) override { events.push_back("play:" + name); }
        void setMusicMode(int mode) override { events.push_back("mode:" + std::to_string(mode)); }
        void stopMusic() override { events.push_back("stop"); }
        void fadeMusic() override { events.push_back("fade"); }
        void fadeMusicForTicks(unsigned ticks) override { events.push_back("fade:" + std::to_string(ticks)); }
        void playEffect(int number) override { events.push_back("effect:" + std::to_string(number)); }
        void update() override {}
        void setupSourceDriver(int mode) override { events.push_back("setup:" + std::to_string(mode)); }
        void resetSourceDriver(int) override { events.push_back("reset"); }
        void initializeSourceMidi(int, const std::string& name) override {
            events.push_back("init:" + name);
        }
    } service;
    pm2::RetailAudioState baseline;
    baseline.serial = 17;
    baseline.musicMode = 1;
    baseline.midiInitialized = true;
    baseline.command = pm2::RetailAudioCommandKind::Effect;
    baseline.playing = true;
    baseline.currentResource = "G1.MMD";
    pm2::AudioCommandConsumer consumer;
    consumer.reconcile(baseline, service);
    require(service.events == std::vector<std::string>{"mode:1", "reset", "init:INITGM.MMD", "play:G1.MMD"},
            "MIDI restore must initialize before replay without replaying stale effect");
    require(!consumer.consume(baseline, service), "restored serial must not replay");
    baseline.serial++;
    require(consumer.consume(baseline, service), "fresh audio serial was dropped");
    service.events.clear();
    baseline.fading = true;
    baseline.fadeTicksRemaining = 87;
    consumer.reconcile(baseline, service);
    require(service.events == std::vector<std::string>{"mode:1", "reset", "init:INITGM.MMD", "play:G1.MMD", "fade:87"},
            "restored fade must use the remaining source ticks");
    service.events.clear();
    auto command = baseline;
    command.serial = baseline.serial - 1;
    require(!consumer.consume(command, service), "stale pre-baseline command replayed");
    command.command = pm2::RetailAudioCommandKind::SetMode;
    command.lastMusicOperation = 4;
    command.serial = baseline.serial + 1;
    require(consumer.consume(command, service), "MMD setup dropped");
    command.serial++;
    require(consumer.consume(command, service), "repeated MMD setup dropped");
    command.serial++;
    command.lastMusicOperation = 7;
    require(consumer.consume(command, service), "MIDI unit selection dropped");
    require(service.events == std::vector<std::string>{"setup:0","mode:1","setup:0","mode:1","mode:1"},
            "MUSIC(4) setup must not be conflated with MUSIC(7) unit selection");
    consumer.reset();
    command.serial=1;
    require(consumer.consume(command,service), "fresh session serial rejected");
}

void testSelectorAbiAndAudioQueue() {
    Fixture fixture;
    fixture.writeScript("SLCPOS(6,48,180)\r\nPOS_AX=AX\r\nSLCTBAK(6)\r\nAX=123\r\nSLCTX(\"yes,no\")\r\nCHOICE=ISLCT\r\nAFTER_AX=AX\r\nSLCT(\"a,b\")\r\nCANCEL=ISLCT\r\nDONE=1");
    pm2::RetailSession retail(fixture.root);
    retail.session().setInteractive(true);
    retail.session().start("F1PT.GNX");
    (void)retail.advanceAt(0);
    auto& vm = retail.session().runtime();
    require(retail.view().pendingNative == "SLCTX", "SLCTX did not yield");
    require(vm.variable("POS_AX") == 6 && vm.variable("WIDSBANK") == 0 &&
            vm.variable("PM2_SLCT_FRAME_BANK_PLUS_ONE") == 7,
            "SLCPOS AX or SLCTBAK one-shot bank mismatch");
    require(!retail.submitSelectionAt(-1, 1), "host accepted SLCTX cancel");
    retail.session().setDialogSelection(-1);
    (void)retail.advanceAt(2);
    require(retail.view().pendingNative == "SLCTX" && vm.variable("AX") == 123,
            "direct SLCTX cancel escaped or changed AX");
    require(retail.submitSelectionAt(1, 3), "valid SLCTX choice rejected");
    require(retail.view().pendingNative == "SLCT" && vm.variable("CHOICE") == 1 &&
            vm.variable("AFTER_AX") == 123 && vm.variable("PM2_SLCT_FRAME_BANK_PLUS_ONE") == 1,
            "SLCTX ABI or next default bank incorrect");
    (void)retail.submitSelectionAt(-1, 4);
    require(vm.variable("DONE") == 1 && vm.variable("CANCEL") == -1,
            "SLCT no longer supports cancel");

    Fixture setupFixture;
    setupFixture.writeScript("MUSIC(3)\r\nMUSIC(5)\r\nMUSIC(4)\r\nMUSIC(5)\r\nMUSIC(7,1)\r\nMUSIC(0,\"INITGM\")\r\nMUSIC(5)\r\nMUSIC(4)\r\nDONE=1");
    pm2::RetailSession setup(setupFixture.root);
    pm2::SourceAudioCapabilities caps; caps.fmReady=true; caps.gmReady=true;
    setup.session().setSourceAudioCapabilities(caps);
    setup.session().start("F1PT.GNX");
    (void)setup.advanceAt(0);
    const auto setupEvents=setup.session().takeAudioCommands();
    require(setupEvents.size()==8 && setupEvents[5].midiInitialized &&
            setupEvents[6].midiInitialized && !setupEvents[7].midiInitialized,
            "M_INIT must preserve MIDI init but repeated M_SETUP_MMD must clear it");
    for (std::size_t i=0;i<setupEvents.size();++i)
        require(setupEvents[i].serial==i+1,"source command FIFO lost order");

    Fixture audioFixture;
    audioFixture.writeScript("PLAY(1003)\r\nMUSIC(8,60)\r\nMUSIC(6,2)\r\nMUSIC(9,20)\r\nMUSIC(2)\r\nMUSIC(1)\r\nDONE=1");
    pm2::RetailSession sound(audioFixture.root);
    sound.session().start("F1PT.GNX");
    // DMUSIC M_PLAY_NM updates the number but only emits audio when enabled.
    const_cast<pm2::PmBasicRuntime&>(sound.session().runtime()).setVariable("MUSIC_ONOFF", 1);
    const_cast<pm2::PmBasicRuntime&>(sound.session().runtime()).setVariable("FLAG_FM_ENABLE", 1);
    (void)sound.advanceAt(0);
    const auto commands = sound.session().takeAudioCommands();
    using C = pm2::RetailAudioCommandKind;
    require(commands.size() == 4 && commands[0].command == C::PlayNumber &&
            commands[0].currentResource == "B3.M" && commands[1].command == C::Effect &&
            commands[1].lastEffect == 2 && commands[2].command == C::Fade &&
            commands[3].command == C::Stop, "audio command order or timer isolation failed");
    require(sound.session().takeAudioCommands().empty(), "audio events replayed after drain");

    Fixture namesFixture;
    namesFixture.writeScript("PARC(5)\r\nMUSIC(0,\"P1 extra\")\r\nMUSIC(0,\"P2.M\")\r\nMUSIC(0,\"1234567890123456789012345\")\r\nDONE=1");
    pm2::RetailSession names(namesFixture.root);
    names.session().setSourceAudioCapabilities(caps);
    names.session().start("F1PT.GNX");
    names.session().setHostNumericVariable("MUSIC_ONOFF", 1);
    names.session().setHostNumericVariable("FLAG_FM_ENABLE", 1);
    (void)names.advanceAt(0);
    const auto namedEvents = names.session().takeAudioCommands();
    require(names.session().runtime().variable("FLAG_FM_BORD")==1 &&
            names.session().runtime().variable("FLAG_MIDI_BORD")==1,
            "PARC(5) did not persist board flags");
    require(namedEvents.size()==3 && namedEvents[0].currentResource=="P1.M" &&
            namedEvents[1].currentResource=="P2.M.M" &&
            namedEvents[2].currentResource=="12345678901234567890.M",
            "source PAT_FLNSET terminator/length/suffix mismatch");

    Fixture disabledFixture;
    disabledFixture.writeScript("PLAY(1003)\r\nMUSIC(8,60)\r\nDONE=1");
    pm2::RetailSession disabled(disabledFixture.root);
    disabled.session().start("F1PT.GNX");
    (void)disabled.advanceAt(0);
    require(disabled.session().takeAudioCommands().empty() &&
            disabled.session().runtime().variable("MUSIC_NUM") == 1003 &&
            disabled.session().runtime().variable("NOW_MUSIC_NUM") == 1003 &&
            disabled.session().runtime().variable("PM2_TIMER1_REMAINING") == 0,
            "disabled music must preserve source numbers without host play");

    Fixture fadeFixture;
    fadeFixture.writeScript("PLAY(1003)\r\nMUSIC(8,60)\r\nMUSIC(2)\r\nWAITU\r\nDONE=1");
    pm2::RetailSession fade(fadeFixture.root);
    fade.session().start("F1PT.GNX");
    const_cast<pm2::PmBasicRuntime&>(fade.session().runtime()).setVariable("MUSIC_ONOFF", 1);
    const_cast<pm2::PmBasicRuntime&>(fade.session().runtime()).setVariable("FLAG_FM_ENABLE", 1);
    const_cast<pm2::PmBasicRuntime&>(fade.session().runtime()).setVariable("FLAG_MIDI_ENABLE", 1);
    const_cast<pm2::PmBasicRuntime&>(fade.session().runtime()).setVariable("MIDI_SOUND_UNIT", 1);
    (void)fade.advanceAt(0);
    auto events = fade.session().takeAudioCommands();
    require(events.size() == 2 && events[0].currentResource == "B3G.MMD" &&
            events[0].musicMode == 1 && events[1].command == C::Fade &&
            fade.session().runtime().variable("FOUT_TIMER") == 360,
            "MIDI priority, bridge filename, or source fade timer incorrect");
    fade.session().setHostTick60(359);
    require(fade.session().takeAudioCommands().empty() &&
            fade.session().runtime().variable("FOUT_TIMER") == 1,
            "source fade ended early");
    fade.session().setHostTick60(360);
    events = fade.session().takeAudioCommands();
    require(events.size() == 1 && events[0].command == C::Stop &&
            fade.session().runtime().variable("FOUT_TIMER") == 0 &&
            !events[0].playing && !events[0].fading,
            "INTMUS did not stop once at the fade deadline");
}

void testDeveloperFestivalSchedule() {
    Fixture fixture;
    std::ofstream(fixture.root / "TEST.TXT", std::ios::binary)
        << "SCHED_SECTION[0]=2\r\nSCHED_WORKS[0]=8\r\nSCH_STARTDAY[0]=19\r\n"
           "SCH_ENDDAY[0]=21\r\nSCH_COUNT=3\r\nSCH_NOW=2\r\nLOAD(\"SSRUNS\")\r\n";
    std::ofstream(fixture.root / "SSRUNS.TXT", std::ios::binary)
        << "A=SCHED_SECTION[3]\r\nB=SCHED_WORKS[3]\r\n"
           "C=SCH_STARTDAY[3]\r\nD=SCH_ENDDAY[3]\r\nRET\r\n";
    const auto provider = pm2::ScriptProvider::open(fixture.root);
    for (bool developer : {false, true}) {
        pm2::Pc98ScriptSession session(provider);
        if (developer) session.enableDeveloperShops();
        session.setInteractive(false);
        session.start("TEST.TXT");
        const auto result = session.step(10000);
        require(!session.active(), "festival fixture did not finish: " + result.detail);
        const auto& vm = session.runtime();
        require(vm.variable("SCHED_SECTION[0]") == (developer ? 4 : 2) &&
                    vm.variable("SCH_NOW") == (developer ? 0 : 2),
                "festival schedule was not initialized exclusively for developer entry");
        require(vm.variable("A") == (developer ? 0 : 8) && vm.variable("B") == 19 &&
                    vm.variable("C") == 21 && vm.variable("D") == (developer ? 1 : 3),
                "schedule indexes did not preserve adjacent source words");
    }
}

void testAnimationUsesEventBank() {
    Fixture fixture;
    writeSolidPt1Rect(fixture.root, "RAW.PT1", 2, 2, 1);
    writeSolidPt1Rect(fixture.root, "FRM04.PT1", 1, 1, 3);
    writeSolidPt1Rect(fixture.root, "EV.PT1", 1, 1, 2);
    writeSolidPt1Rect(fixture.root, "TAIL.PT1", 1, 1, 4);
    fixture.writeScript(
        "WWIVENT(3,0,\"EV\")\r\nWWANIME(14,1)\r\nWWANIME(4,1)\r\n"
        "WWANIME(6,1,\"TAIL\")\r\nWWANIME(7,1,2,1,0)\r\nWWANIME(5,1)\r\n"
        "B1=PM2_PICTUER_LOAD_BANK\r\nPTBK(2)\r\nWWANIME(11,1,\"RAW\",5)\r\n"
        "B2=PM2_PICTUER_LOAD_BANK\r\nB3=PM2_PTBK_BANK\r\n"
        "B4=MY_PUT_BANK\r\nPIC(11)\r\nWWANIME(99,1)\r\n"
        "WWANIME(10,1,0,0,0,180)\r\nWWANIME(5,1)");
    const auto provider = pm2::ScriptProvider::open(fixture.root);
    pm2::Pc98ScriptSession session(provider);
    session.setInteractive(false);
    session.start("F1PT.GNX");
    const auto result = session.step(10000);
    require(!session.active(), "animation fixture did not finish: " + result.detail);
    const auto& vm = session.runtime();
    require(vm.variable("B1") == 4 && vm.variable("B2") == 0 &&
                vm.variable("B3") == 5 && vm.variable("B4") == 2,
            "WWANIME confused the event load, physical, and reserved banks");
    require(vm.variable("PM2_PIC_DRAW_TARGET") == 0,
            "WWANIME did not reset the PIC draw target");
    const auto& pixels = session.videoState().legacyWritePage().indexedPixels;
    require(pixels.at(64 * 640 + 104) == 2 && pixels.at(65 * 640 + 120) == 4,
            "event bank record zero or masked animation frame was lost");
}

void testEffectWaitRegisters() {
    for (const auto& [selector, frames] :
         {std::pair{2, 9}, std::pair{9, 11}, std::pair{10, 11},
          std::pair{11, 10}, std::pair{12, 10}, std::pair{13, 7}}) {
        Fixture fixture;
        fixture.writeScript("PALET_SET(0)\r\nEFC(" +
                            std::to_string(selector) + ")");
        const auto provider = pm2::ScriptProvider::open(fixture.root);
        pm2::Pc98ScriptSession session(provider);
        session.setInteractive(true);
        session.start("F1PT.GNX");
        for (int tick = 0; tick <= frames * 2; ++tick) {
            session.setHostTick60(tick);
            (void)session.step(10000);
            const int phase = tick / 2;
            int hue = 0;
            int saturation = 100;
            int brightness = 100;
            int white = 0;
            switch (selector) {
            case 2:
                if (phase % 3 == 2) {
                    saturation = 10;
                    white = 60;
                }
                break;
            case 9:
                brightness = saturation = 50 + 5 * std::min(phase, 10);
                break;
            case 10:
                brightness = saturation = 100 - 5 * std::min(phase, 10);
                break;
            case 11:
                hue = 20 * std::min(phase + 1, 9);
                white = 4 * std::min(phase + 1, 9);
                break;
            case 12:
                hue = 180 - 20 * std::min(phase + 1, 9);
                white = 36 - 4 * std::min(phase + 1, 9);
                break;
            case 13: {
                const int step = std::min(phase, 6);
                white = 20 * std::min(step, 6 - step);
                break;
            }
            }
            const auto& vm = session.runtime();
            require(vm.variable("CRXVEW") == hue &&
                        vm.variable("CRXCNS") == saturation &&
                        vm.variable("CRXBRI") == brightness &&
                        vm.variable("CRXWHI") == white,
                    "EFC register mismatch at selector " + std::to_string(selector) +
                        ", tick " + std::to_string(tick));
            require(session.active() == (tick < frames * 2),
                    "EFC wait finished at the wrong tick");
        }
    }
}

void testDiskHeaderWords() {
    Fixture fixture;
    pm2::Pc98SaveData save;
    save.saveYear = 1214;
    save.saveMonth = 7;
    save.saveWeekday = 3;
    save.saveDay = 19;
    pm2::Pc98SaveFile::write(fixture.root / "F101.GNX", save);
    std::ofstream(fixture.root / "F102.GNX");
    fixture.writeScript(
        "FFDISK(3,101)\r\nFIRST_SLOT=DAT_NUMBER\r\nFIRST_YEAR=HD_YEAR\r\n"
        "FIRST_MONTH=HD_MONTH\r\nFIRST_WEEK=HD_WEEK\r\nFIRST_DAY=HD_DAY\r\n"
        "FFDISK(3,2)\r\nSTATUS=AX");
    const auto provider = pm2::ScriptProvider::open(fixture.root);
    pm2::Pc98ScriptSession session(provider);
    session.setClassicSaveDirectory(fixture.root);
    session.setInteractive(false);
    session.start("F1PT.GNX");
    (void)session.step(10000);
    const auto& vm = session.runtime();
    require(vm.variable("FIRST_SLOT") == 101 && vm.variable("FIRST_YEAR") == 1214 &&
                vm.variable("FIRST_MONTH") == 7 && vm.variable("FIRST_WEEK") == 3 &&
                vm.variable("FIRST_DAY") == 19,
            "FFDISK did not publish the slot word and populated header");
    require(vm.variable("DAT_NUMBER") == 2 && vm.variable("STATUS") == 0 &&
                vm.variable("HD_YEAR") == 0 && vm.variable("HD_MONTH") == 0 &&
                vm.variable("HD_WEEK") == 0 && vm.variable("HD_DAY") == 0,
            "FFDISK did not publish the zero-filled second header");
}

void testTerminalTextCallKeepsBothRows() {
    Fixture fixture;
    fixture.writeScript(
        "TXLC(5,5,260,0)\r\nTXOPEN(5)\r\n"
        "TXA(FIRST)\x81\x45" "TXA(FAMILY)\r\n@L\r\n"
        "TXPOINT(16)\x82\xa0");
    pm2::Pc98GlyphAtlas atlas;
    addSolidTestGlyphs(atlas, "AB16\x81\x45\x82\xa0");
    const auto provider = pm2::ScriptProvider::open(fixture.root);
    for (bool paced : {false, true}) {
        pm2::Pc98ScriptSession session(provider);
        session.setPc98GlyphAtlas(&atlas);
        session.setInteractive(paced);
        session.start("F1PT.GNX");
        auto& vm = const_cast<pm2::PmBasicRuntime&>(session.runtime());
        vm.setStringVariable("FIRST", "A");
        vm.setStringVariable("FAMILY", "B");
        if (paced) {
            vm.setVariable("FLAG_TIMER1", 1);
            vm.setVariable("WAIT_TIMER1", 2);
        }
        std::uint64_t tick = 0;
        for (int step = 0; step < 32 && session.active(); ++step) {
            session.setHostTick60(tick);
            const auto result = session.step(10000);
            require(result.reason != pm2::RuntimeResult::StopReason::UnsupportedStatement &&
                        result.reason != pm2::RuntimeResult::StopReason::NotCompiledLine,
                    result.detail);
            tick += std::max(1, vm.variable("PM2_VSYNC_MAIN_REMAINING"));
        }
        require(!session.active(), "caption fixture did not finish");
        const auto text = vm.stringVariable("PM2_TX_BUFFER[5]");
        require(std::count(text.begin(), text.end(), '\n') == 2,
                "terminal text call duplicated the following explicit LF");
        const auto x = vm.variable("PM2_TX_SCROLL_BASE_X[5]") * 8;
        const auto y = vm.variable("PM2_TX_SCROLL_BASE_Y[5]");
        require(vm.variable("PM2_TX_TEXT_Y[5]") == y + 44,
                "the two-line caption scrolled");
        const auto& page = session.videoState().legacyWritePage();
        require(page.indexedPixels.at(y * 640 + x) == 15 &&
                    page.indexedPixels.at((y + 22) * 640 + x) == 15,
                "one of the two caption rows disappeared");
    }
}

void testEquipmentRightColumnFocus() {
    Fixture fixture;
    fixture.writeScript("ITEMPRN(5,1)\r\nITEMID_CNT=12\r\nITEMSLCT(1)");
    pm2::RetailSession retail(fixture.root);
    retail.session().start("F1PT.GNX");
    retail.enterRetailPresentation();
    (void)retail.advanceAt(0);
    require(retail.view().pendingNative == "ITEMSLCT" &&
                retail.view().item.functionEnabled,
            "equipment fixture did not reach its selector");
    pm2::ShellState shell;
    using Direction = pm2::Pm2FocusDirection;
    for (const auto& [id, direction, inward] :
         {std::tuple{11, Direction::Up, Direction::Down},
          std::tuple{7, Direction::Down, Direction::Up}}) {
        shell.ui_focus_semantic_id = id;
        require(retail.setItemSelectorFocus(id), "cannot focus equipment edge");
        require(pm2::move_retail_ui_focus(shell, retail, direction) &&
                    shell.ui_focus_semantic_id == id,
                "equipment focus wrapped at a right-column edge");
        require(pm2::move_retail_ui_focus(shell, retail, inward) &&
                    shell.ui_focus_semantic_id != id,
                "inward equipment movement was clamped");
    }
}

void testMainCommandDayLifecycleAndExit() {
    Fixture fixture;
    // MAINLOOP.TXT:64-75: clear both OFF flags, then compare dates.
    std::ofstream(fixture.root / "MAINLOOP.TXT", std::ios::binary)
        << "PARC(1,\"DSKTOOL.COM\",1,0)\r\nVAL_YEAR=1210\r\nVAL_MONTH=4\r\nVAL_DAY=2\r\n"
           "*MAINSTART\r\nPARC(2,102,2,0)\r\nPARC(2,102,6,0)\r\n"
           "IF ( E_ETC[90]=VAL_DAY E_ETC[36]=VAL_MONTH E_ETC[37]=VAL_YEAR )\r\n"
           "\tPARC(2,102,6,1)\r\n"
           "IF ( E_ETC[91]=VAL_DAY E_ETC[38]=VAL_MONTH E_ETC[39]=VAL_YEAR )\r\n"
           "\tPARC(2,102,2,1)\r\n"
           "PARC(2,101)\r\nCMND_NUM=BX\r\n"
           "IF (CMND_NUM=2)\r\n\tE_ETC[91]=VAL_DAY\r\n\tE_ETC[38]=VAL_MONTH\r\n\tE_ETC[39]=VAL_YEAR\r\n"
           "IF (CMND_NUM=6)\r\n\tE_ETC[90]=VAL_DAY\r\n\tE_ETC[36]=VAL_MONTH\r\n\tE_ETC[37]=VAL_YEAR\r\n"
           "IF (CMND_NUM=0) VAL_DAY=VAL_DAY+1\r\n"
           "GOTO MAINSTART\r\n";
    pm2::RetailSession retail(fixture.root);
    retail.session().setInteractive(true);
    retail.session().start("MAINLOOP.TXT");
    (void)retail.advanceAt(0);
    const auto flags = [&](int talk, int castle) {
        const auto& vm = retail.session().runtime();
        require(retail.view().pendingInput == pm2::PendingInputKind::MainMenu &&
                vm.variable("PM2_MAIN_COMMAND_ENABLED[2]") == talk &&
                vm.variable("PM2_MAIN_COMMAND_ENABLED[6]") == castle,
                "MAINLOOP day flags incorrect: expected " + std::to_string(talk) + "," + std::to_string(castle));
    };
    flags(1,1);
    (void)retail.submitSelectionAt(5,1); flags(1,1);
    (void)retail.submitSelectionAt(2,2); flags(0,1);
    (void)retail.submitSelectionAt(2,3); flags(0,1);
    (void)retail.submitSelectionAt(5,4); flags(0,1);
    (void)retail.submitSelectionAt(6,5); flags(0,0);
    (void)retail.submitSelectionAt(0,6); flags(1,1);

    Fixture endFixture;
    endFixture.writeScript("*ASK\r\nSLCTX(\"yes,no\")\r\nIF (ISLCT=0)\r\n\tEND\r\nGOTO ASK");
    pm2::RetailSession ending(endFixture.root);
    ending.session().setInteractive(true);
    ending.session().start("F1PT.GNX");
    ending.enterRetailPresentation();
    (void)ending.advanceAt(0);
    (void)ending.submitSelectionAt(1,1);
    require(!ending.shouldExitApplication() && ending.session().active(), "No ended session");
    (void)ending.submitSelectionAt(0,2);
    require(ending.shouldExitApplication() && ending.session().runtime().variable("FLAGEXIT") == 1,
            "source END did not reach application termination predicate");
    ending.enterShellPresentation();
    require(!ending.shouldExitApplication(), "shell return classified as application termination");
}

} // namespace

int main() {
    try {
        testMainCommandDayLifecycleAndExit();
        testDiskHeaderWords();
        testEffectWaitRegisters();
        testAnimationUsesEventBank();
        testDeveloperFestivalSchedule();
        testEquipmentRightColumnFocus();
        testTerminalTextCallKeepsBothRows();
        testSelectorAbiAndAudioQueue();
        testAudioCheckpointConsumerReinitializesMidi();
        testTimer2AdvancesWithoutStatusPoll();
        testTimerWordAndStrictWait();
        testRegisterBankAndIrqOrder();
        testHeldF3SourceInterrupt();
        testF3SynchronousFade();
        testSourceMouseSequence();
        testLiveWaitKeepsChordPhase();
        testDemoShortcutAndHostInputExtension();
        testMuswatWaitsForStableTwoButtonPress();
        testTxfReleaseWaitPreservesRegisters();
        testMuswatLiveWaitProgress();
        testPcAtMuswatUsesThirtySamples();
        testMswwatTextPauseBlinkAndPress();
        testTextVsyncDoesNotConsumeBasicTimer1();
        testFadeVsyncPreservesBasicDeadline();
        testTournamentNameFrameBottom();
        testTournamentShockPreservesBasicDeadline();
        testInterruptFadeVisibleDuringBasicWait();
        testEndingScrollVsyncPreservesBasicDeadline();
        testMswwatSharedCounterAndDiskHeldButton();
        testMswwatPhaseCarriesAcrossCalls();
        testTextPageClearWithHeldMouse();
        testMswwatDiskErrorWaitStartsReleasedAndReturnsOnPress();
        testDiskErrorKeepsPtlaBankAndEarlierRecord();
        testMouseReadCallbacksUseSourceActiveLowBits();
        testMouseButtonDebounceBoundary();
        testMouseDirectionAndExplicitMask();
        testKeyboardLocateAndReturnRegisters();
        std::cout << "PASS WAITU/MUSWAT/MSWWAT source button waits, debounce, text pause blink, and live continuation\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "FAIL " << error.what() << '\n';
        return 1;
    }
}
