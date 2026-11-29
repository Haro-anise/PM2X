# 98fmplayer integration — Linux verification

Based on the Japanese-only public snapshot of internal revision `094a39db5800b439f3d145fbddcad2be8790f832` (`97a67db1e09e8d2dcdcaa8c6fea45c485f485183`). The 98fmplayer 0.1.14 source subset is from the supplied archive, with its original BSD-2-Clause license retained. The EFC adapter was written against the observed file layout and 98fmplayer's PMD interface; it does not incorporate PMDmini or PMDWin implementation code.

## Build and checks

- Linux x86-64, Release CMake configure and complete build: PASS.
- Eight asset-free CTest tests: PASS (8/8), including newly added synthetic PMD/EFC playback, end-of-stream, empty effect and invalid EFC rejection checks.
- Private resource probes used 38 `.M` files and one `PM2EFC.EFC` extracted from a separately supplied disk image. All 39 SHA-256 values matched the previous Japanese retail resource audit inventory. Each song rendered nonzero PCM at 44.1 kHz, for up to 15 seconds per song. Six finished within that interval; the remaining 32 were still active. This is a bounded playback probe, not a complete track/loop or waveform comparison.
- All 127 EFC entries were checked: 16 nonempty entries generated nonzero PCM and ended; the 111 empty entries returned silence and inactive state. No retail content is included in the repository.

## Design and limitations

- PMD music and effects are loaded from the existing resource provider. Effects use their original offset table, command streams and voice records, wrapped in an in-memory PMD container with relative command addresses preserved. Effect tick cadence uses timer B at 224, approximately the original 9.216 ms timer A interval. Effect rendering uses an independent OPNA instance; the music instance's FM6 output is masked while the effect sequence owns the channel. Release tails and chip sharing are not cycle-exact. Music fades apply to the music PCM bus only.
- Both PMD and EFC output is synthesized at 55,467 Hz and linearly resampled to SDL's output rate. The original EFC commands are not copied into project source; data is read at runtime.
- Rhythm ROM is optional and supplied by the user; external PMD sample banks are not loaded. Upstream PMD/OPNA emulation is not fully accurate, and malformed or untrusted PMD streams have not been security-fuzzed. Use original game files.
- Full game audio command routing, audible original-hardware comparison, sound fidelity, complete playthrough, external Munt playback, and non-Linux builds/devices remain unverified. No R36S claim. The public build retains Japanese-only support.
- The bundled upstream code is supplied under its stated BSD-2-Clause license; independent verification of every upstream table's historical provenance is outside this integration check. The original game rights notices still apply.
