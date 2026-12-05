// Actual retail opening, SDL software renderer, synthetic glyphs if no font supplied.
// No game data or font is distributed with this test.
#include "pm2/pc98_system_palette.hpp"
#include "pm2/pc98_text.hpp"
#include "pm2/pm2_renderer.hpp"
#include "pm2/retail_session.hpp"
#include "pm2/sdl2_compat.hpp"
#include <algorithm>
#include <filesystem>
#include <iostream>
#include <set>
#include <stdexcept>
#include <vector>
using namespace pm2;
void check(bool ok, const char* why) {
    if (!ok)
        throw std::runtime_error(why);
}
struct Stats {
    std::string next;
    uint64_t tick{};
    int scroll{}, polls{}, skip{}, shownScroll{}, shownPoll{}, presents{}, blankBootstrap{};
    std::set<uint64_t> hashes;
    std::vector<size_t> pollLines;
};
Stats run(const char* root, Pc98GlyphAtlas& font, SDL_Renderer* renderer, SDL_Texture* texture,
          int mode) {
    RetailSession r(root);
    r.enableOpeningPresentationSync();
    auto& s = r.session();
    s.setPc98GlyphAtlas(&font);
    // Direct source entry deliberately bypasses NAMEIN (which can skip opening).
    s.start("OPENING.TXT");
    s.setHostNumericVariable("P_BORTHMONTH", 5);
    s.setHostNumericVariable("P_BORTHDAY", 11);
    s.setHostNumericVariable("P_SYUGOSEI", 1);
    uint64_t base = 0;
    r.enterRetailPresentation();
    r.advanceAt(base);
    if (mode == 1 || mode == 2)
        r.setHostKeyPressedAt(Pc98HostKey::F3, true, base);
    PM2Renderer raster(Pc98HostLayout::retail640x480(), &font, &r.visualCatalog());
    Stats st;
    bool released = false;
    for (uint64_t tick = base; tick < base + 60000; tick += 4) {
        const auto scroll = s.runtime().variable("PM2_OPENING_SCROLL_FRAMES_COPIED");
        const auto polls = s.runtime().variable("PM2_PARC_TIMER_KEY_POLL_COUNT");
        if (r.view().currentProgram != "OPENING.TXT") {
            st.next = r.view().currentProgram;
            st.tick = tick - base;
            st.scroll = scroll;
            st.polls = polls;
            st.skip = s.runtime().variable("FLAG_SKIP");
            return st;
        }
        if (r.openingFrameAwaitingPresentation()) {
            const auto reason = r.view().pendingReason;
            const auto line = r.view().pendingSourceLine;
            // A busy renderer misses several ticks. Neither pumping nor direct advance
            // may cross the pending frame before SDL presents it.
            check(!r.pumpFrameAt(tick + 1), "unpresented pump advanced");
            r.advanceAt(tick + 2);
            check(r.openingFrameAwaitingPresentation() &&
                      s.runtime().variable("PM2_OPENING_SCROLL_FRAMES_COPIED") == scroll &&
                      s.runtime().variable("PM2_PARC_TIMER_KEY_POLL_COUNT") == polls &&
                      r.view().pendingSourceLine == line,
                  "unpresented frame overwritten");
            if (reason == "OPENING.COM frame pacing") {
                ++st.shownScroll;
                check(scroll == st.shownScroll, "scroll presentation skipped");
            }
            if (reason == "PC-98 timer/key poll") {
                ++st.shownPoll;
                st.pollLines.push_back(line);
            }
            Image image;
            std::string error;
            auto view = r.view();
            if (!view.palette.committedDisplay.active) {
                view.palette.committedDisplay = pc98ResidentPaletteBank()[0];
                ++st.blankBootstrap;
            }
            if (!raster.render(r.screenContext(), SceneId::RetailBoot, &view, image, error)) {
                // Direct OPENING.TXT entry has no inherited startup raster yet. Only that
                // initial inactive page is modeled as blank, never an active source page.
                if (view.background.active)
                    throw std::runtime_error(r.view().pendingReason + ": " + error);
                ++st.blankBootstrap;
                image.width = 640;
                image.height = 480;
                image.pixels.assign(640 * 480 * 4, 0);
            }
            check(image.valid() && image.width == 640 && image.height == 480, "render dimensions");
            check(SDL_UpdateTexture(texture, nullptr, image.pixels.data(), int(image.width * 4)) ==
                      0,
                  SDL_GetError());
            check(SDL_RenderClear(renderer) == 0 &&
                      SDL_RenderCopy(renderer, texture, nullptr, nullptr) == 0,
                  SDL_GetError());
            SDL_RenderPresent(renderer);
            r.notifyFramePresented();
            ++st.presents;
            uint64_t hash = 1469598103934665603ULL;
            for (auto p : image.pixels) {
                hash ^= p;
                hash *= 1099511628211ULL;
            }
            st.hashes.insert(hash);
        }
        if (mode == 2 && !released && scroll == 430) {
            r.setHostKeyPressedAt(Pc98HostKey::F3, false, tick + 2);
            released = true;
        }
        if (mode == 3 && r.view().pendingReason == "PC-98 timer/key poll") {
            r.setHostKeyPressedAt(Pc98HostKey::MainPlus, true, tick + 2);
            check(s.readKeyTen().special == 3, "PLUS matrix not visible");
            r.setHostKeyPressedAt(Pc98HostKey::MainPlus, false, tick + 2);
        }
        (void)r.pumpFrameAt(tick + 3);
        const auto p = r.progress();
        check(p.kind != RetailProgressKind::Fault &&
                  p.kind != RetailProgressKind::UnclassifiedYield,
              "opening execution stopped");
    }
    throw std::runtime_error("opening timeout");
}
int main(int argc, char** argv) {
    try {
        if (argc < 2 || !std::filesystem::is_directory(argv[1]))
            return 77;
        Pc98GlyphAtlas font;
        std::string error;
        if (argc > 2 && argv[2][0] != '\0')
            check(loadPc98JpnFontBmpFile(argv[2], font, error), error.c_str());
        else {
            for (int i = 0; i < 256; ++i)
                font.glyphs[kPc98AnkGlyphBase + i] = {8, 16, std::vector<uint8_t>(128, 1)};
            for (int y = 33; y <= 126; ++y)
                for (int x = 33; x <= 126; ++x)
                    font.glyphs[(y << 8) | x] = {16, 16, std::vector<uint8_t>(256, 1)};
        }
        SDL_setenv("SDL_VIDEODRIVER", "dummy", 1);
        check(SDL_Init(SDL_INIT_VIDEO) == 0, SDL_GetError());
        auto* window = SDL_CreateWindow("PM2X opening regression", 0, 0, 640, 480, 0);
        check(window != nullptr, SDL_GetError());
        auto* renderer = SDL_CreateRenderer(window, -1, SDL_RENDERER_SOFTWARE);
        check(renderer != nullptr, SDL_GetError());
        auto* texture = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_RGBA32,
                                          SDL_TEXTUREACCESS_STREAMING, 640, 480);
        check(texture != nullptr, SDL_GetError());
        auto n = run(argv[1], font, renderer, texture, 0),
             f = run(argv[1], font, renderer, texture, 1),
             r = run(argv[1], font, renderer, texture, 2),
             p = run(argv[1], font, renderer, texture, 3);
        for (auto [name, s] : std::initializer_list<std::pair<const char*, Stats>>{
                 {"normal", n}, {"F3", f}, {"release", r}, {"PLUS", p}})
            std::cout << name << " ticks=" << s.tick << " scroll=" << s.scroll
                      << " polls=" << s.polls << " shown_scroll=" << s.shownScroll
                      << " shown_polls=" << s.shownPoll << " presents=" << s.presents
                      << " distinct_presented=" << s.hashes.size()
                      << " blank_bootstrap=" << s.blankBootstrap << " next=" << s.next
                      << " final_FLAG_SKIP=" << s.skip << std::endl;
        for (const auto* s : {&n, &f, &r})
            check(s->scroll == 430 && s->shownScroll == 430 && s->polls == 74 &&
                      s->shownPoll == 74 && s->skip == 0,
                  "opening boundary counts differ");
        check(n.pollLines == f.pollLines && f.pollLines == r.pollLines,
              "source wait order differs");
        check(f.tick < n.tick && r.tick > f.tick, "F3 pace/release");
        check(p.scroll == 0 && p.polls == 1 && p.tick < f.tick && p.next == n.next,
              "PLUS did not exit opening via source key branch");
        SDL_DestroyTexture(texture);
        SDL_DestroyRenderer(renderer);
        SDL_DestroyWindow(window);
        SDL_Quit();
        std::cout
            << "PASS SDL presentation barrier, 430 scroll frames, 74 polls, F3 release and PLUS\n";
    } catch (const std::exception& e) {
        std::cerr << "FAIL " << e.what() << std::endl;
        return 1;
    }
}
