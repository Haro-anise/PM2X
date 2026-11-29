# PM2X — Princess Maker 2 native engine reconstruction

Experimental C++20 reconstruction of the 1993 Japanese PC-9801 game engine, based on the original 8086 assembly source released by [ritsuro](https://github.com/ritsuro/PrincessMaker2xPC9801). PM2X runs the game logic natively; the executable does not require a PC-98 or x86 CPU emulator.

This is an unofficial, early development snapshot based on internal revision `094a39db5800b439f3d145fbddcad2be8790f832`. It is not a standalone copy of the game. The original Japanese PC-98 retail data and compatible bitmap font must be supplied by the user. This edition is not endorsed by the original rights holders.

## Features and status

- Native PM-BASIC interpreter, archive and image readers, indexed 16-color graphics, PC-98 VRAM/page and palette behavior.
- Game logic for character creation, scheduling, events, adventure, combat, festivals and classic saves; full playthrough and pixel-perfect parity are not yet established.
- General MIDI via an external FluidSynth shared library and user-supplied SoundFont.
- Optional MT-32/CM-32L synthesis via external Munt (`libmt32emu`) and user-supplied ROMs. The MT-32-enabled build and playback were not verified for this release.
- **Only Linux x86-64 has been built and tested.** No Windows, macOS, Android, ARM or R36S build or device support is claimed.
- Japanese PC-9801 original retail edition only. FM music and FM sound effects are intentionally unsupported; the original audio command semantics remain so scripts can continue running. The startup audio menu filters unavailable backends.

## Build on Linux

Requirements: CMake 3.20+, C++20 compiler, SDL2 shared library, and POSIX threads. On Debian/Ubuntu:

```sh
sudo apt install build-essential cmake libsdl2-dev libfluidsynth3
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j$(nproc)
ctest --test-dir build --output-on-failure
```

The FluidSynth library is dynamically loaded at runtime. Install the package appropriate to your distribution. Munt is optional: install compatible `libmt32emu` development headers and a shared library before configuring, or pass `-DPM2X_ENABLE_MT32EMU=OFF` to disable it explicitly. No network fetch or bundled audio library is required to compile the default build.

## Run

Extract the original Japanese PC-9801 retail files into a directory (including `LIBINDEX.DIR`, `TXRT.LBX`, `NAMEFILE.EMS`, and the other retail archives). Supply a compatible PC-98 bitmap font as `FONT.BMP` in that directory. The current build checks the original Japanese data fingerprints; patched or alternate editions are not supported. The original EXE is not required for normal native gameplay.

```sh
export PM2X_GM_SF2=/path/to/your/soundfont.sf2
./build/pm2x /path/to/japanese-retail-data
```

For optional MT-32 use, set `PM2X_MT32_CONTROL_ROM` and `PM2X_MT32_PCM_ROM` to the respective ROM files, or `PM2X_MT32_ROM_DIR` to a directory containing `MT32_CONTROL.ROM` and `MT32_PCM.ROM` (CM-32L equivalents are also recognized). No ROM, SoundFont or font is provided. Without a working synthesizer the game can run without music; FM effects are silent.

## Verification

Fresh Linux x86-64 Release build and seven asset-free CTest checks passed: MMD stream, cursor, line raster, pattern-bank dispatch, user-wait behavior, native self-test and SDL dummy-driver self-test. These checks do not establish full retail gameplay, audible MIDI fidelity, MT-32 playback or hardware compatibility. The sanitized public snapshot was not tested with retail data.

## Rights and credits

The original assembly source is copyright (c) 2025 ritsuro, distributed under the MIT License. See [the original project README and license](https://github.com/ritsuro/PrincessMaker2xPC9801) and `THIRD_PARTY_NOTICES.md`. Rights in the game Princess Maker 2 belong to Takami Akai / Yonago Gainax Co., Ltd.; the original author asks that commercial use of the game system receive permission directly from the rights holder. This repository does not grant rights to the game, its retail assets, trademarks, ROMs or fonts. No retail archives, character-dialogue scripts, ending resources, or game executable are distributed in this engine snapshot. Resident cursor, icon and palette representations are derived from the published original source; the original notices apply to these materials. The project's intended source license is MIT, subject to the original rights notices.
