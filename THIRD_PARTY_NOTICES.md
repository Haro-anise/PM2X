# Third-party notices

## Original source

[ritsuro/PrincessMaker2xPC9801](https://github.com/ritsuro/PrincessMaker2xPC9801): copyright (c) 2025 ritsuro, MIT. The original programmer's license and game-rights notice must be preserved. See `UPSTREAM_README.md` for the original notice. Princess Maker 2 game rights: Takami Akai / Yonago Gainax Co., Ltd. The upstream author requests direct permission for commercial use of the game system. The original Music Driver P.M.D. is copyright (c) 1989 M. Kajihara (KAJA); the original resident driver is not distributed or linked here. 98fmplayer is a separate implementation of the format.

## Bundled third-party code

[98fmplayer](https://github.com/myon98/98fmplayer), version 0.1.14 from the supplied `98fmplayer-master.zip` (SHA-256 `8bd19f9b742edc6bae01185a4cfa94bef58b585d34b965ec8ee202713cb6089a`). Copyright (c) 2016, Takamichi Horikawa. BSD-2-Clause. The original license is included verbatim in `third_party/98fmplayer/LICENSE` and installed with PM2X binaries. Only the PMD/PPZ8 and portable C OPNA core and required headers are bundled. The upstream GUI, ROMs, data files and other backends are not included. PM2X's own `src/fm98.c` bridge and in-memory EFC adapter are new engine code under MIT. No PMDmini, PMDWin or FMGen source or binaries are included or linked.

## External dependencies (not bundled)

| Dependency | Role | License | Source |
| --- | --- | --- | --- |
| SDL2 | Display, input and queued PCM audio | zlib | https://github.com/libsdl-org/SDL |
| FluidSynth | Optional General MIDI synthesis, dynamically loaded | LGPL-2.1-or-later | https://github.com/FluidSynth/fluidsynth |
| Munt / libmt32emu | Optional MT-32 synthesis, shared library | LGPL-2.1-or-later | https://github.com/munt/munt |

These libraries are installed separately by the user. Their licenses and copyright notices continue to apply to them. Except for the BSD-licensed 98fmplayer source subset described above, no audio library binaries or source trees, SoundFonts, ROM images, fonts, or game-data archives are bundled.

PC-98 hardware behavior and format research is described in the relevant source comments. These comments preserve provenance of technical observations; they do not assert that the referenced programs are bundled or linked.
