#include "pm2/r36s_output_gain.hpp"
#include "pm2/r36s_port.hpp"
#include <fstream>
#include <iostream>
#include <limits>
#include <stdexcept>
using namespace pm2;
void require(bool condition, const char* name) {
    if (!condition)
        throw std::runtime_error(name);
}
int main(int argc, char** argv) {
    try {
        require(argc == 2, "temporary directory required");
        const PresentationInputViewport pc98{0, 40, 640, 400}, host{};
        require(r36sStretchSource(true, pc98), "PC98 stretch");
        require(!r36sStretchSource(true, host) && !r36sStretchSource(false, pc98),
                "host frame cropped");
        require(r36sScreenToFrame(0, 0, true, pc98) == std::pair{0, 40}, "top stretched point");
        require(r36sScreenToFrame(639, 479, true, pc98) == std::pair{639, 439},
                "bottom stretched point");
        require(r36sScreenToFrame(15, 20, false, host) == std::pair{15, 20}, "host coords changed");
        require(r36sScreenToFrame(-1, 20, true, pc98) == std::pair{-1, -1}, "outside input");
        for (int y = 0; y < 480; ++y) {
            const auto point = r36sScreenToFrame(320, y, true, pc98);
            const auto source = pc98.toSource(point.first, point.second);
            require(source.first == 320 && source.second == y * 400 / 480,
                    "render/source mismatch");
        }
        auto v = r36sWindowViewport(1280, 720);
        require(v.x == 160 && v.y == 0 && v.width == 960 && v.height == 720, "wide viewport");
        auto q = sdl_pointer_to_logical_640x480(640, 360, v);
        require(q.inside_viewport && q.x == 320 && q.y == 240, "window centre");
        require(!sdl_pointer_to_logical_640x480(0, 360, v).inside_viewport, "outside letterbox");
        v = r36sWindowViewport(640, 600);
        require(v.y == 60 && v.height == 480 && v.width == 640, "tall viewport");
        require(r36sWindowViewport(0, 480).width == 0, "invalid window");
        bool held = false, dropped = false;
        require(r36sDiscardPadEdge(true, true, held, dropped) && held && dropped,
                "blocked down not latched");
        require(r36sDiscardPadEdge(true, false, held, dropped), "blocked held press replayed");
        require(r36sDiscardPadEdge(false, false, held, dropped) && !held && !dropped,
                "discarded release");
        require(!r36sDiscardPadEdge(true, false, held, dropped), "fresh down lost");
        held = true;
        require(r36sDiscardPadEdge(true, true, held, dropped) && !dropped,
                "duplicate blocked accepted key changed ownership");
        require(!r36sDiscardPadEdge(false, false, held, dropped), "accepted release lost");
        R36SNavigationRepeat repeat;
        const auto t0 = R36SNavigationRepeat::Clock::time_point{};
        using namespace std::chrono_literals;
        repeat.press(t0);
        require(!repeat.poll(t0 + 349ms) && repeat.poll(t0 + 350ms), "navigation initial delay");
        require(!repeat.poll(t0 + 439ms) && repeat.poll(t0 + 440ms), "navigation repeat interval");
        repeat.release();
        require(!repeat.poll(t0 + 1000ms), "navigation repeat after release");
        R36SHeldKeys ownership;
        Pc98HostInput input;
        R36SPortSettings bindings;
        bindings.setDefaults();
        Pc98HostKey l3{}, xkey{};
        require(bindings.keyForButton(SDL_CONTROLLER_BUTTON_LEFTSTICK, l3) &&
                    l3 == Pc98HostKey::MainPlus,
                "L3 default PLUS");
        require(bindings.keyForButton(SDL_CONTROLLER_BUTTON_X, xkey) && xkey == Pc98HostKey::F3,
                "X default F3");
        require(!bindings.keyForButton(SDL_CONTROLLER_BUTTON_RIGHTSTICK, l3),
                "R3 should be unused");
        for (int button = 0; button < SDL_CONTROLLER_BUTTON_MAX; ++button) {
            Pc98HostKey key{};
            if (!bindings.keyForButton(button, key))
                continue;
            ownership.set(button, key);
            input.setKeyPressed(key, true);
            const auto matrix = input.keyTable();
            for (int tick = 0; tick < 180; ++tick) {
                input.advanceSourceTick();
                require(ownership.held(key) && input.hostKeyPressed(key) &&
                            input.keyTable() == matrix,
                        "held key lost across source ticks");
            }
            ownership.set(button, std::nullopt);
            input.setKeyPressed(key, false);
            require(!ownership.held(key) && !input.hostKeyPressed(key), "key release lost");
        }
        ownership.set(SDL_CONTROLLER_BUTTON_A, Pc98HostKey::F3);
        ownership.set(SDL_CONTROLLER_BUTTON_X, Pc98HostKey::F3);
        ownership.set(SDL_CONTROLLER_BUTTON_A, std::nullopt);
        require(ownership.held(Pc98HostKey::F3), "shared mapping released prematurely");
        ownership.clear();
        require(!ownership.held(Pc98HostKey::F3), "overlay release did not clear owner");
        input.setPhysicalMouseButtons(true, true);
        for (int tick = 0; tick < 180; ++tick) {
            input.advanceSourceTick();
            require(input.hostPhysicalButtons().leftDown && input.hostPhysicalButtons().rightDown,
                    "held mouse buttons lost");
        }
        input.setPhysicalMouseButtons(false, false);
        require(!input.hostPhysicalButtons().leftDown && !input.hostPhysicalButtons().rightDown,
                "mouse release lost");
        auto root = std::filesystem::path(argv[1]);
        std::filesystem::create_directories(root);
        auto config = root / "settings.cfg";
        std::string error;
        R36SPortSettings settings;
        std::ofstream(config) << "mouse_sensitivity=nan\n";
        require(!settings.loadOrCreate(config, error), "nonfinite config accepted");
        std::ofstream(config) << "mouse_sensitivity=1.8\nvolume=25\ndebug=on\n";
        require(settings.loadOrCreate(config, error), "valid config failed");
        std::ofstream(config) << "button_l3=none\nvolume=25\n";
        require(settings.loadOrCreate(config, error) &&
                    settings.keyForButton(SDL_CONTROLLER_BUTTON_LEFTSTICK, l3) &&
                    l3 == Pc98HostKey::MainPlus && settings.volumePercent == 25,
                "legacy L3 migration");
        std::ofstream(config) << "button_l3=help\n";
        require(settings.loadOrCreate(config, error) &&
                    settings.keyForButton(SDL_CONTROLLER_BUTTON_LEFTSTICK, l3) &&
                    l3 == Pc98HostKey::Help,
                "custom L3 preserved");
        std::ofstream(config) << "mapping_version=2\nbutton_l3=none\n";
        require(settings.loadOrCreate(config, error) &&
                    !settings.keyForButton(SDL_CONTROLLER_BUTTON_LEFTSTICK, l3),
                "explicit V2 L3 unbind");
        R36SPortOverlay menu;
        menu.openSettings();
        require(menu.pausesGame(), "settings clock not paused");
        menu.handleButton(SDL_CONTROLLER_BUTTON_B, true, settings);
        require(!menu.pausesGame() && menu.mode() == R36SPortMode::Game, "settings resume");
        // Exit selection starts on No, never quits on a release, and returns
        // to the menu (or to the game when opened directly via a chord).
        menu.openSettings();
        auto press = [&](int b) { return menu.handleButton(b, true, settings); };
        press(SDL_CONTROLLER_BUTTON_DPAD_UP); // wrap from Resume to Exit
        require(!press(SDL_CONTROLLER_BUTTON_A).quitRequested &&
                    menu.mode() == R36SPortMode::ExitConfirm,
                "exit opened and quit at once");
        require(!press(SDL_CONTROLLER_BUTTON_A).quitRequested &&
                    menu.mode() == R36SPortMode::Settings,
                "default No not safe");
        press(SDL_CONTROLLER_BUTTON_A);
        press(SDL_CONTROLLER_BUTTON_DPAD_LEFT);
        require(!menu.handleButton(SDL_CONTROLLER_BUTTON_A, false, settings).quitRequested,
                "release quit");
        require(press(SDL_CONTROLLER_BUTTON_A).quitRequested, "Yes did not quit");
        menu.resume();
        menu.openSettings();
        press(SDL_CONTROLLER_BUTTON_DPAD_UP);
        auto reset = press(SDL_CONTROLLER_BUTTON_A);
        require(!reset.resetRequested && !reset.quitRequested &&
                    menu.mode() == R36SPortMode::ResetConfirm && menu.pausesGame(),
                "reset confirmation");
        reset = press(SDL_CONTROLLER_BUTTON_A);
        require(!reset.resetRequested && menu.mode() == R36SPortMode::Settings,
                "reset defaults No");
        press(SDL_CONTROLLER_BUTTON_A);
        press(SDL_CONTROLLER_BUTTON_DPAD_LEFT);
        require(!menu.handleButton(SDL_CONTROLLER_BUTTON_A, false, settings).resetRequested,
                "reset on release");
        reset = press(SDL_CONTROLLER_BUTTON_A);
        require(reset.resetRequested && !reset.quitRequested, "reset distinguished from exit");
        menu.resume();
        menu.openExitConfirm();
        press(SDL_CONTROLLER_BUTTON_DPAD_LEFT);
        press(SDL_CONTROLLER_BUTTON_DPAD_RIGHT);
        require(!press(SDL_CONTROLLER_BUTTON_A).quitRequested && menu.mode() == R36SPortMode::Game,
                "direct exit cancel");
        menu.openSettings();
        menu.openExitConfirm();
        press(SDL_CONTROLLER_BUTTON_DPAD_LEFT);
        require(!press(SDL_CONTROLLER_BUTTON_B).quitRequested &&
                    menu.mode() == R36SPortMode::Settings,
                "B did not cancel");
        menu.openExitConfirm();
        require(!press(SDL_CONTROLLER_BUTTON_A).quitRequested &&
                    menu.mode() == R36SPortMode::Settings,
                "No not reset on reopen");
        menu.resume();
        require(r36sOutputGainPercent(0) == 0 && r36sOutputGainPercent(25) == 200 &&
                    r36sOutputGainPercent(100) == 400,
                "gain curve");
        require(r36sOutputSample(1000, 400) == 4000 && r36sOutputSample(-1000, 400) == -4000,
                "quiet sample amplification");
        for (int v = 0; v <= 100; ++v) {
            const int gain = r36sOutputGainPercent(v);
            require(r36sOutputSample(0, gain) == 0, "DC offset introduced");
            int prior = -32768;
            for (int sample = -32768; sample <= 32767; ++sample) {
                const int actual = r36sOutputSample(static_cast<std::int16_t>(sample), gain);
                require(actual >= prior, "gain wraps or is not monotone");
                require(v != 0 || actual == 0, "zero volume not silent");
                if (sample >= 0)
                    require(actual == -r36sOutputSample(static_cast<std::int16_t>(-sample), gain),
                            "positive/negative asymmetry");
                prior = actual;
            }
        }
        menu.toggleKeyboard();
        require(!menu.pausesGame(), "virtual keyboard cannot drive source waits");
        const auto down = menu.handleButton(SDL_CONTROLLER_BUTTON_A, true, settings);
        const auto up = menu.handleButton(SDL_CONTROLLER_BUTTON_A, false, settings);
        require(down.keyChanged && down.keyDown && up.keyChanged && !up.keyDown &&
                    down.key == up.key,
                "virtual key edge mismatch");
        std::cout
            << "PASS: held mapped keys (180 source ticks each), shared mappings, held mouse "
               "buttons, navigation repeat, source viewport, letterbox, discarded input edges, "
               "settings, virtual keyboard, exit confirmation, exhaustive output gain\n";
    } catch (const std::exception& e) {
        std::cerr << "FAIL: " << e.what() << '\n';
        return 1;
    }
}
