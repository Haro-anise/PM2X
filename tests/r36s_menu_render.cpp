// Host-only SDL software-renderer preview, no retail resources required.
#include "pm2/r36s_port.hpp"
#include <filesystem>
#include <iostream>
#include <stdexcept>
using namespace pm2;
static void require(bool ok, const char* why) {
    if (!ok)
        throw std::runtime_error(why);
}
int main(int argc, char** argv) {
    try {
        require(argc == 2, "provide a screenshot directory");
        const std::filesystem::path dir(argv[1]);
        std::filesystem::create_directories(dir);
        require(SDL_Init(0) == 0, SDL_GetError());
        auto* surface = SDL_CreateRGBSurfaceWithFormat(0, 640, 480, 32, SDL_PIXELFORMAT_ARGB8888);
        require(surface != nullptr, SDL_GetError());
        auto* renderer = SDL_CreateSoftwareRenderer(surface);
        require(renderer != nullptr, SDL_GetError());
        R36SPortSettings settings;
        settings.setDefaults();
        R36SPortOverlay menu;
        menu.openSettings();
        auto render = [&](const char* file) {
            SDL_SetRenderDrawColor(renderer, 41, 45, 53, 255);
            SDL_RenderClear(renderer);
            menu.draw(renderer, settings);
            SDL_RenderPresent(renderer);
            require(SDL_SaveBMP(surface, (dir / file).string().c_str()) == 0, SDL_GetError());
        };
        menu.handleButton(SDL_CONTROLLER_BUTTON_DPAD_DOWN, true, settings);
        render("settings.bmp");
        menu.openResetConfirm();
        render("reset_no.bmp");
        menu.handleButton(SDL_CONTROLLER_BUTTON_B, true, settings);
        menu.openExitConfirm();
        render("exit_no.bmp");
        menu.handleButton(SDL_CONTROLLER_BUTTON_DPAD_LEFT, true, settings);
        render("exit_yes.bmp");
        SDL_DestroyRenderer(renderer);
        SDL_FreeSurface(surface);
        SDL_Quit();
        std::cout
            << "PASS: settings and both exit-selection states rendered by SDL software renderer\n";
    } catch (const std::exception& e) {
        std::cerr << "FAIL: " << e.what() << '\n';
        return 1;
    }
}
