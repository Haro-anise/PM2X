PM2X for R36S

Enable the optional SDL frontend with -DPM2X_R36S_PORT=ON.
It uses SDL GameController mappings and supports the raw GO-Super
joystick. The desktop build keeps its existing window and PCM queue.

Build and package on Linux x86-64:
  platform/r36s/build-r36s.sh /path/to/build-r36s
  platform/r36s/package-r36s.sh /path/to/build-r36s

The build script prepares Arm GNU 11.3 and an AArch64 sysroot under
R36S_SDK_ROOT. Set R36S_SKIP_SDK_PREPARE=1 to reuse an existing SDK.
The validation script checks the ELF architecture, loader, SDL2
dependency and glibc version ceiling. Device testing is separate.

Extract the ZIP into the directory containing ports/. Add original
Japanese PC-9801 retail files and FONT.BMP under ports/pm2x/game/.
Save files and settings use ports/pm2x/saves/ and ports/pm2x/config/.

X holds the original F3 key. L3 sends PLUS to skip the opening when
the game accepts it. Open settings with START. The controller
configuration supports remapping and explicit unbind with none.
Set PM2X_RAW_PAD=0 to use standard SDL mappings on a GO-Super device.

FM uses the included 98fmplayer engine. Supply SDL2 on the target
system. General MIDI optionally uses an external FluidSynth shared
library and SoundFont. MT-32 requires external libmt32emu at build
and runtime and appropriate user-supplied ROMs. See the main README
for the environment variables. The package contains the application
and license notices. Game and synthesizer data are supplied separately.
