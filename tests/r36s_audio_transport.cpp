#include "pm2/resource_provider.hpp"
#include "pm2/sdl_audio.hpp"

#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <stdexcept>
#include <thread>

int main(int argc, char** argv) {
    if (argc != 2 || !std::filesystem::is_directory(argv[1])) {
        std::cout << "SKIP: Japanese retail data are required\n";
        return 77;
    }

    try {
        using namespace std::chrono_literals;
        const auto resources = pm2::ResourceProvider::open(argv[1]);
        pm2::SdlAudioService audio(resources);
        if (!audio.initialize()) throw std::runtime_error(audio.lastError());

        audio.setMusicMode(2);
        audio.playMusic("P1.M");
        audio.playEffect(1);
        for (int i = 0; i < 100 && audio.renderedFrames() < 8192; ++i)
            std::this_thread::sleep_for(10ms);

        if (audio.renderedFrames() < 8192 || audio.currentMusic() != "P1.M")
            throw std::runtime_error("FM audio did not continue across the SDL callback");
        audio.setVolumePercent(0);
        if (audio.volumePercent() != 0)
            throw std::runtime_error("output volume did not reach zero");
        audio.resetSession(2);
        if (!audio.currentMusic().empty())
            throw std::runtime_error("session reset retained FM music");
        std::cout << "PASS: 98fmplayer FM source and SDL callback transport\n";

        if (const char* font = std::getenv("PM2X_GM_SF2"); font && *font) {
            const auto before = audio.renderedFrames();
            audio.resetSession(1);
            audio.setVolumePercent(100);
            audio.initializeSourceMidi(1, "INITGM.MMD");
            audio.playMusic("G1.MMD");
            for (int i = 0; i < 100 && audio.renderedFrames() - before < 8192; ++i)
                std::this_thread::sleep_for(10ms);
            if (audio.renderedFrames() - before < 8192 || audio.currentMusic() != "G1.MMD")
                throw std::runtime_error("GS audio callback did not receive frames: " + audio.lastError());
            std::cout << "PASS: external FluidSynth GS source and SDL callback transport\n";
        } else {
            std::cout << "SKIP: GS requires PM2X_GM_SF2\n";
        }
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "FAIL: " << error.what() << '\n';
        return 1;
    }
}
