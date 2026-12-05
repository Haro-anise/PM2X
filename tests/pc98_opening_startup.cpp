
#include "pm2/pc98_text.hpp"
#include "pm2/retail_session.hpp"
#include "pm2/retail_shell_bridge.hpp"
#include <cstdint>
#include <filesystem>
#include <iostream>
#include <map>
#include <stdexcept>
using namespace pm2;
void check(bool ok, const char* msg) {
    if (!ok)
        throw std::runtime_error(msg);
}
struct Stats {
    unsigned long long tick = 0, scrollTicks = 0;
    int scroll = 0, polls = 0, skip = 0;
};
Stats opening(const char* root, Pc98GlyphAtlas& font, int mode, int batch) {
    RetailSession retail(root);
    auto& s = retail.session();
    s.setPc98GlyphAtlas(&font);
    s.start("OPENING.TXT");
    s.setHostNumericVariable("P_BORTHMONTH", 5);
    s.setHostNumericVariable("P_BORTHDAY", 11);
    s.setHostNumericVariable("P_SYUGOSEI", 1);
    retail.enterRetailPresentation();
    retail.advanceAt(0);
    if (mode == 1 || mode == 2) {
        retail.setHostKeyPressedAt(Pc98HostKey::F3, true, 0);
        check(s.readKeyTen().special == -1, "F3 is a special key");
    }
    Stats out;
    uint64_t tick = 0, start = 0;
    bool inScroll = false, released = false;
    for (; tick < 50000;) {
        auto p = retail.progress();
        const auto& v = retail.view();
        const auto scroll = s.runtime().variable("PM2_OPENING_SCROLL_FRAMES_COPIED");
        if (v.currentProgram != "OPENING.TXT") {
            out.tick = tick;
            out.scroll = scroll;
            out.polls = s.runtime().variable("PM2_PARC_TIMER_KEY_POLL_COUNT");
            out.skip = s.runtime().variable("FLAG_SKIP");
            check(out.scroll == 430, "scroll count");
            check(out.skip == 0, "unexpected skip");
            return out;
        }
        check(p.kind != RetailProgressKind::Fault && p.kind != RetailProgressKind::Finished &&
                  p.kind != RetailProgressKind::UnclassifiedYield &&
                  p.kind != RetailProgressKind::Choice &&
                  p.kind != RetailProgressKind::KeyboardWait &&
                  p.kind != RetailProgressKind::UserAcknowledgement,
              "unexpected opening boundary");
        const bool scrolling = v.pendingReason == "OPENING.COM frame pacing";
        if (scrolling && !inScroll) {
            inScroll = true;
            start = tick;
        }
        if (inScroll && !scrolling) {
            inScroll = false;
            out.scrollTicks = tick - start;
        }
        if (mode == 2 && !released && scroll >= 430) {
            retail.setHostKeyPressedAt(Pc98HostKey::F3, false, tick);
            released = true;
        }
        tick += scrolling ? batch : 1;
        (void)retail.pumpFrameAt(tick);
    }
    throw std::runtime_error("opening timeout");
}
void display(const char* root, Pc98GlyphAtlas& font, int audio) {
    RetailSession r(root);
    auto& s = r.session();
    s.setPc98GlyphAtlas(&font);
    SourceAudioCapabilities caps;
    caps.fmReady = caps.mt32Ready = caps.gmReady = true;
    s.setSourceAudioCapabilities(caps);
    check(r.startFromTitleAt(0), "start");
    bool chosen = false;
    uint64_t tick = 0;
    for (int i = 0; i < 300; i++) {
        const auto& v = r.view();
        if (v.startupSelector == Pc98StartupSelectorKind::Audio && !chosen) {
            check(r.submitSelectionAt(audio, ++tick), "audio select");
            chosen = true;
            continue;
        }
        if (v.startupSelector == Pc98StartupSelectorKind::Display) {
            check(chosen, "display before audio");
            check(s.runtime().variable("ISLCT") == audio, "stale audio selection missing");
            check(v.pendingSelection == 0, "display default not color");
            ShellState shell;
            sync_shell_to_retail(shell, v, r.screenContext());
            check(shell.ui_focus_semantic_id == 0, "display host focus not color");
            check(r.setSourceDialogFocus(1), "display explicit selection");
            sync_shell_to_retail(shell, r.view(), r.screenContext());
            // Explicit keyboard/mouse focus should not be reset to color.
            check(shell.ui_focus_semantic_id == 1, "explicit LCD focus lost");
            std::cout << "PASS audio index " << audio
                      << " -> display default color, explicit LCD preserved\n";
            return;
        }
        tick = std::max(tick + 1,
                        r.hostWait().startTick + std::max<uint64_t>(1, r.hostWait().requiredTicks));
        r.advanceAt(tick);
    }
    throw std::runtime_error("display not reached");
}
int main(int argc, char** argv) {
    try {
        if (argc != 3 || !std::filesystem::is_directory(argv[1]) ||
            !std::filesystem::is_regular_file(argv[2]))
            return 77;
        Pc98GlyphAtlas font;
        std::string error;
        check(loadPc98JpnFontBmpFile(argv[2], font, error), "font load");
        display(argv[1], font, 1);
        display(argv[1], font, 2);
        const auto normal = opening(argv[1], font, 0, 1);
        const auto fast = opening(argv[1], font, 1, 1);
        const auto batched = opening(argv[1], font, 1, 4);
        const auto released = opening(argv[1], font, 2, 4);
        for (auto [name, x] : std::initializer_list<std::pair<const char*, Stats>>{
                 {"normal", normal},
                 {"held", fast},
                 {"held_batch4", batched},
                 {"release_after_scroll", released}})
            std::cout << name << " ticks=" << x.tick << " scroll_ticks=" << x.scrollTicks
                      << " scroll=" << x.scroll << " polls=" << x.polls << " skip=" << x.skip
                      << "\n";
        check(fast.scrollTicks < normal.scrollTicks, "no acceleration");
        check(batched.scrollTicks <= fast.scrollTicks + 4, "lost elapsed IRQ");
        check(released.tick > fast.tick + 1000, "release did not restore normal pacing");
        check(normal.polls == fast.polls && fast.polls == released.polls &&
                  fast.polls == batched.polls,
              "dialogue timer checks lost");
        std::cout << "PASS F3 held, batched IRQs, release, no script skip\n";
    } catch (const std::exception& e) {
        std::cerr << "FAIL " << e.what() << "\n";
        return 1;
    }
}
