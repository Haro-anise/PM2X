#include "pc98_script_session_shared.hpp"

namespace pm2 {

void Pc98ScriptSession::applyP10Off(PmBasicAbiState& state) {
    runtime_.setVariable("PM2_PC98_PALETTE_P10_ATTACHED", 0);
    // TMVPLT(0) disables the shared interrupt timer unconditionally.
    runtime_.setVariable("PM2_PC98_PALETTE_IRQ_ATTACHED", 0);
    // PLTEFC.ASM PLTINT_P10_OFF -> C1SETCLR -> V98SETCLR writes the
    // hardware color register directly. The source never tests whether
    // a PT1 staging table is active. Preserve day/night source constants.
    const bool daylight = readVariable(state, "FLAG_DAYLIGHT") == 1;
    const Pc98Hsb color = daylight
        ? Pc98Hsb{23U, 100U, 100U}
        : Pc98Hsb{240U, 100U, 7U};
    writeVariable(state, "CLRCDE", 11);
    writeVariable(state, "CLRVEW", color.hue);
    writeVariable(state, "CLRCNS", color.saturation);
    writeVariable(state, "CLRBRI", color.brightness);
    pc98WriteDirectDisplayColor(palette_, 11U, color);
    palette_.committedDisplay.revision = nextPc98PaletteRevision(
        palette_.committedDisplay.revision);
}
void Pc98ScriptSession::applyP10On(PmBasicAbiState&) {
    // PLTINT_P10_ON sets the P10 flag and calls TMVPLT(1). It deliberately
    // leaves the oscillator state untouched on reattachment.
    runtime_.setVariable("PM2_PC98_PALETTE_P10_ATTACHED", 1);
    runtime_.setVariable("PM2_PC98_PALETTE_IRQ_ATTACHED", 1);
}

void Pc98ScriptSession::registerNativesEffects() {
    const auto publishAudioState = [this](PmBasicAbiState& state) {
        writeVariable(state, "PM2_AUDIO_SERIAL",
                      static_cast<std::int32_t>(audio_.serial & 0x7fffffffULL));
        writeVariable(state, "PM2_AUDIO_COMMAND",
                      static_cast<std::int32_t>(audio_.command));
        writeVariable(state, "PM2_AUDIO_MUSIC_OP", audio_.lastMusicOperation);
        writeVariable(state, "PM2_AUDIO_ARG", audio_.argument);
        writeVariable(state, "PM2_AUDIO_MODE", audio_.musicMode);
        writeVariable(state, "PM2_AUDIO_NUMBER", audio_.currentNumber);
        writeVariable(state, "PM2_AUDIO_EFFECT", audio_.lastEffect);
        writeVariable(state, "PM2_AUDIO_PLAYING", audio_.playing ? 1 : 0);
        writeVariable(state, "PM2_AUDIO_FADING", audio_.fading ? 1 : 0);
        writeVariable(state, "PM2_AUDIO_MIDI_INIT_MODE_PLUS_ONE",
                      audio_.midiInitialized ? audio_.musicMode + 1 : 0);
        writeStringVariable(state, "PM2_AUDIO_RESOURCE", audio_.currentResource);
    };

    // DMUSIC selects the MIDI driver before FM when both are enabled.
    const auto sourceMusicMode = [this](PmBasicAbiState& state) {
        return readVariable(state, "FLAG_MIDI_ENABLE") == 1
            ? (readVariable(state, "MIDI_SOUND_UNIT") == 1 ? 1 : 0) : 2;
    };
    const auto sourceDriverEnabled = [this](PmBasicAbiState& state) {
        return readVariable(state, "FLAG_MIDI_ENABLE") == 1 ||
               readVariable(state, "FLAG_FM_ENABLE") == 1;
    };
    nativeApi_.registerFunction("PLAY", [this, publishAudioState, sourceMusicMode, sourceDriverEnabled](PmBasicAbiState& state) {
        const auto requested = static_cast<std::uint16_t>(state.ax);
        if (readVariable(state, "NOW_MUSIC_NUM") == requested) {
            publishAudioState(state);
            return;
        }
        writeVariable(state, "MUSIC_NUM", requested);
        writeVariable(state, "NOW_MUSIC_NUM", requested);
        // M_PLAY_NM updates both numbers even when M_PLAY returns early.
        if (readVariable(state, "MUSIC_ONOFF") == 0) return;
        writeVariable(state, "FOUT_TIMER", 0);
        if (!sourceDriverEnabled(state)) return;
        audio_.musicMode = sourceMusicMode(state);
        audio_.command = RetailAudioCommandKind::PlayNumber;
        audio_.lastMusicOperation = -1;
        audio_.argument = requested;
        audio_.currentNumber = requested;
        audio_.currentResource = numberedMusicResource(requested, audio_.musicMode);
        audio_.playing = true;
        audio_.fading = false;
        audio_.sourceScript = state.sourceScript;
        audio_.sourceLine = state.sourceLine;
        ++audio_.serial;
        pendingAudioCommands_.push_back(audio_);
        publishAudioState(state);
    });

    nativeApi_.registerFunction("MUSIC", [this, publishAudioState, sourceMusicMode, sourceDriverEnabled](PmBasicAbiState& state) {
        // BBCTOOL3 MUSIC: unsigned WORD bounds check, then return on miss.
        if (static_cast<std::uint16_t>(state.ax) >= 11U) return;
        bool hostCommand = false;
        switch (state.ax) {
        case 0: { // named MMD play path retained by the source ABI
            // DMUSIC.ASM M_PLAY returns before touching the supplied name
            // whenever the source music system is off.
            if (readVariable(state, "MUSIC_ONOFF") == 0) break;
            writeVariable(state, "FOUT_TIMER", 0);
            if (!sourceDriverEnabled(state)) break;
            audio_.musicMode = sourceMusicMode(state);
            auto resource = state.callOrigin == PmBasicAbiCallOrigin::Source && state.readGuestString
                ? state.readGuestString(static_cast<std::uint16_t>(state.si))
                : (state.stringArguments.empty() ? std::string{} : state.stringArguments.front());
            // PAT_FLNSET copies at most 20 bytes, stopping at <= space,
            // and appends the selected driver extension unconditionally.
            // Keep the host-generated resource API's explicit suffix support.
            const bool sourceCall = state.callOrigin == PmBasicAbiCallOrigin::Source;
            if (sourceCall) {
                const auto end = std::find_if(resource.begin(), resource.end(),
                    [](unsigned char byte) { return byte <= 0x20; });
                resource.resize(std::min<std::size_t>(20, end - resource.begin()));
            } else if (resource.empty()) {
                throw Error("MUSIC(0) requires a source music resource");
            }
            const auto separator = resource.find_last_of("/\\");
            auto basename = normalized(separator == std::string::npos
                                           ? resource
                                           : resource.substr(separator + 1U));
            const auto extension = basename.rfind('.');
            if (!sourceCall && extension != std::string::npos) basename.resize(extension);
            const int initMode = basename == "INITMT" ? 0 :
                                 basename == "INITGM" ? 1 : -1;
            if (initMode >= 0) {
                if (audio_.musicMode != initMode) {
                    throw Error("MUSIC init resource " + basename +
                                " does not match selected source MIDI mode " +
                                std::to_string(audio_.musicMode));
                }
                if (!sourceAudioCapabilities_.supportsMusicMode(initMode)) {
                    throw Error("MUSIC init resource " + basename +
                                " is unsupported: " +
                                sourceAudioCapabilities_.unavailableReason(initMode));
                }
                if (sourceCall || resource.find('.') == std::string::npos) resource += ".MMD";
                audio_.midiInitialized = true;
                audio_.command = RetailAudioCommandKind::InitializeSourceMidi;
                audio_.currentNumber = -1;
                audio_.currentResource = std::move(resource);
                audio_.playing = false;
                audio_.fading = false;
                hostCommand = true;
                break;
            }
            if (sourceCall || resource.find('.') == std::string::npos) {
                resource += audio_.musicMode == 2 ? ".M" : ".MMD";
            }
            audio_.command = RetailAudioCommandKind::PlayNamed;
            audio_.currentNumber = -1;
            audio_.currentResource = std::move(resource);
            audio_.playing = true;
            audio_.fading = false;
            hostCommand = true;
            break;
        }
        case 1: // immediate stop
            // DMUSIC.ASM M_STOP is an immediate no-op while MUSIC_ONOFF is 0.
            if (readVariable(state, "MUSIC_ONOFF") == 0) break;
            writeVariable(state, "NOW_MUSIC_NUM", 0);
            writeVariable(state, "FOUT_TIMER", 0);
            audio_.command = RetailAudioCommandKind::Stop;
            audio_.currentNumber = -1;
            audio_.currentResource.clear();
            audio_.playing = false;
            audio_.fading = false;
            hostCommand = true;
            break;
        case 2: // source fade request
            // DMUSIC.ASM M_FDOT has the same MUSIC_ONOFF guard as M_STOP.
            if (readVariable(state, "MUSIC_ONOFF") == 0) break;
            writeVariable(state, "NOW_MUSIC_NUM", 0);
            if (!sourceDriverEnabled(state)) break;
            writeVariable(state, "FOUT_TIMER", 360); // DMUSIC FOUT_LENGTH
            audio_.command = RetailAudioCommandKind::Fade;
            audio_.fading = true;
            audio_.fadeTicksRemaining = 360U;
            hostCommand = true;
            break;
        case 3: // M_SETUP_PMD: FM/PMD driver selected, not merely a no-op
            writeVariable(state, "FLAG_FM_ENABLE",
                          sourceAudioCapabilities_.supportsMusicMode(2) ? 1 : 0);
            if (audio_.musicMode != sourceMusicMode(state)) audio_.midiInitialized = false;
            if (audio_.musicMode == 2) {
                audio_.playing = false;
                audio_.fading = false;
                audio_.currentNumber = -1;
                audio_.currentResource.clear();
            }
            audio_.musicMode = sourceMusicMode(state);
            audio_.command = RetailAudioCommandKind::SetMode;
            hostCommand = true;
            break;
        case 4: // M_SETUP_MMD: MIDI driver (MT-32 until MUSIC(7,1))
            writeVariable(state, "FLAG_MIDI_ENABLE",
                          sourceAudioCapabilities_.midiReady() ? 1 : 0);
            // mmdsrt is a new driver setup even if the selected unit is unchanged.
            audio_.midiInitialized = false;
            if (audio_.musicMode != 2 || audio_.musicMode != sourceMusicMode(state)) {
                audio_.playing = false;
                audio_.fading = false;
                audio_.currentNumber = -1;
                audio_.currentResource.clear();
            }
            audio_.musicMode = sourceMusicMode(state);
            audio_.command = RetailAudioCommandKind::SetMode;
            hostCommand = true;
            break;
        case 5: // M_INIT stops both source drivers, without resetting sound-unit memory
            writeVariable(state, "FOUT_TIMER", 0);
            writeVariable(state, "NOW_MUSIC_NUM", 0);
            // DMUSIC.ASM sets MUSIC_ONOFF when either driver is enabled but
            // deliberately leaves its previous value untouched otherwise.
            if (sourceDriverEnabled(state)) {
                writeVariable(state, "MUSIC_ONOFF", 1);
            }
            if (audio_.musicMode != sourceMusicMode(state)) audio_.midiInitialized = false;
            audio_.musicMode = sourceMusicMode(state);
            audio_.command = RetailAudioCommandKind::ResetSourceDriver;
            audio_.currentNumber = -1;
            audio_.currentResource.clear();
            audio_.playing = false;
            audio_.fading = false;
            hostCommand = true;
            break;
        case 8: // M_TIMER: V-SYNC timer1, gated by MUSIC_ONOFF.
            {
                const auto requested = static_cast<std::int32_t>(static_cast<std::uint16_t>(state.bx));
                const auto timer = readVariable(state, "MUSIC_ONOFF") != 0
                    ? requested : 0;
                writeVariable(state, "PM2_TIMER1_REMAINING", timer);
                writeVariable(state, "PM2_TIMER1_ACTIVE", timer > 0 ? 1 : 0);
                writeVariable(state, "PM2_TIMER1_CHECKS", 0);
            }
            break;
        case 9: // M_TIMER2: V-SYNC timer7, gated by MUSIC_ONOFF.
            {
                const auto requested = static_cast<std::int32_t>(static_cast<std::uint16_t>(state.bx));
                const auto timer = readVariable(state, "MUSIC_ONOFF") != 0
                    ? requested : 0;
                writeVariable(state, "PM2_TIMER7_REMAINING", timer);
                writeVariable(state, "PM2_TIMER7_ACTIVE", timer > 0 ? 1 : 0);
                writeVariable(state, "PM2_TIMER7_CHECKS", 0);
            }
            break;
        case 10: { // M_TIMER2WAIT: wait for timer7 without blocking the host.
            const auto remaining = std::max<std::int32_t>(
                0, readVariable(state, "PM2_TIMER7_REMAINING"));
            if (interactive_ && remaining > 0) {
                state.yield = true;
                state.repeatOnYield = true;
                state.yieldReason = "MUSIC Timer7 wait";
            } else {
                writeVariable(state, "PM2_TIMER7_REMAINING", 0);
                writeVariable(state, "PM2_TIMER7_ACTIVE", 0);
                writeVariable(state, "PM2_TIMER7_CHECKS",
                              readVariable(state, "PM2_TIMER7_CHECKS") + 1);
                if (hostWaitResumeNative_ == "MUSIC")
                    hostWaitResumeNative_.clear();
            }
            break;
        }
        case 6: // short sound-effect table
            audio_.command = RetailAudioCommandKind::Effect;
            audio_.lastEffect = static_cast<std::uint8_t>(state.bx);
            hostCommand = true;
            break;
        case 7: // P/G numbered-music bank selector
            // M_SETUP_MIDI stores the WORD only. An FM driver is not
            // replaced by MIDI until M_SETUP_MMD actually enables it.
            writeVariable(state, "MIDI_SOUND_UNIT", static_cast<std::uint16_t>(state.bx));
            if (sourceMusicMode(state) != audio_.musicMode) {
                audio_.midiInitialized = false;
                audio_.command = RetailAudioCommandKind::SetMode;
                audio_.musicMode = sourceMusicMode(state);
                hostCommand = true;
            }
            break;
        default:
            throw Error("MUSIC function is outside supported source dispatch");
        }
        if (hostCommand) {
            audio_.lastMusicOperation = state.ax;
            audio_.argument = state.bx;
            audio_.sourceScript = state.sourceScript;
            audio_.sourceLine = state.sourceLine;
            ++audio_.serial;
            pendingAudioCommands_.push_back(audio_);
        }
        publishAudioState(state);
    });

    nativeApi_.registerFunction("EFC", [this](PmBasicAbiState& state) {
        const auto parsedSelector = pc98EfcSelectorFromValue(state.ax);
        if (!parsedSelector) {
            // BBCTOOL3.ASM EFC_EXIT is a silent RET for unsigned WORD
            // selectors >= (JMP_PLTEFC_END-JMP_PLTEFC)/2.  In particular,
            // 0xffff (-1 in PM-BASIC) is not a native-call error.
            return;
        }
        const auto selector = *parsedSelector;
        // Retail EFC(15) dispatches directly to PLTMIX without an argument
        // marshalling wrapper. EFC's dispatcher has already replaced CPU BX
        // with selector*2 (30 for selector 15), while AX/CX/DX depend on the
        // caller and IED05EFC path. Static comparison of the PC-98, DOS/V,
        // Other retail builds identify this as a broken
        // source-call ABI; DOS/KUV share an identical executable. The retail
        // script census found no EFC(15) calls. Keep the separately modeled
        // PLTMIX algorithm and local fixtures, but reject this unsafe entry:
        // C1PLGET indexes palette tables without a range check, so projecting
        // PM-BASIC arguments here would create an invalid/unmodeled host lookup.
        // Static analysis only; runtime behavior has not been measured in NP2
        // or on hardware.
        if (selector == Pc98EfcSelector::PaletteMix)
            throw Error("EFC(15) source CODE01 palette ABI is unsupported: retail call interface is defective");
        syncSourcePaletteSkipWords();
        // PLTOL/EFC(14) does not call IED05EFC. PLTMIX/EFC(15) and the
        // neighboring synchronous selectors do, so only those source paths
        // stop the outstanding PLTINT transition before their own work.
        if ((state.ax >= 0 && state.ax <= 13) ||
            (state.ax >= 15 && state.ax <= 17))
            stopInterruptEfcPaletteTransition();
        if ((state.ax <= 17 && state.ax != 14) ||
            (state.ax >= 20 && state.ax <= 23))
            stopMushaPaletteTransition();
        effect_.operation = state.ax;
        effect_.arg1 = state.bx;
        effect_.arg2 = state.cx;
        effect_.arg3 = state.dx;
        effect_.color = state.bx;
        effect_.sourceScript = state.sourceScript;
        effect_.sourceLine = state.sourceLine;

        const auto clear = [this]() {
            effect_.active = false;
            effect_.kind = 0;
            effect_.level = 0;
        };
        const auto dark = [this](int level) {
            effect_.active = true;
            effect_.kind = kPc98PaletteRegisterEffectKind;
            effect_.level = std::clamp(level, 0, 255);
        };
        const auto light = [this](int level) {
            effect_.active = true;
            effect_.kind = kPc98PaletteRegisterEffectKind;
            effect_.level = std::clamp(level, 0, 255);
        };
        const auto publish = [this, &state]() {
            writeVariable(state, "PM2_EFFECT_LAST", effect_.operation);
            writeVariable(state, "PM2_EFFECT_ARG1", effect_.arg1);
            writeVariable(state, "PM2_EFFECT_ARG2", effect_.arg2);
            writeVariable(state, "PM2_EFFECT_ARG3", effect_.arg3);
            writeVariable(state, "PM2_EFFECT_ACTIVE", effect_.active ? 1 : 0);
            writeVariable(state, "PM2_EFFECT_KIND", effect_.kind);
            writeVariable(state, "PM2_EFFECT_LEVEL", effect_.level);
            writeVariable(state, "PM2_EFFECT_COLOR", effect_.color);
            writeStringVariable(state, "PM2_EFFECT_SOURCE_SCRIPT",
                                effect_.sourceScript);
            writeVariable(state, "PM2_EFFECT_SOURCE_LINE",
                          static_cast<std::int32_t>(effect_.sourceLine));
        };

        const auto sameEfcCall = [&]() {
            const auto& active = videoEffects_.state();
            return active.active && active.selector == state.ax &&
                   active.sourceScript == state.sourceScript &&
                   active.sourceLine == state.sourceLine;
        };
        const auto capturePalette = [this]() {
            const auto& table = palette_.tables[0];
            if (table.active && table.hasSourceHsb) {
                videoEffects_.setOriginalPalette(table.sourceHsb);
            }
        };
        const auto commitPaletteTableZero = [this, &state]() {
            const auto& table = palette_.tables[0];
            if (!table.active || !table.hasSourceHsb) return;
            const auto registers = commitSourceC1PlSet(palette_, table, priorClrRegisters(runtime_));
            writeVariable(state, "PM2_PALETTE_COMMITTED_RECORD", table.record);
            writeVariable(state, "PM2_PALETTE_COMMITTED_VALID", 1);
            writeVariable(state, "CLRCDE", registers.lastCode);
            writeVariable(state, "CLRVEW", registers.lastHsb.hue);
            writeVariable(state, "CLRCNS", registers.lastHsb.saturation);
            writeVariable(state, "CLRBRI", registers.lastHsb.brightness);
        };
        const auto applyColorFull = [this, &state]() {
            // PLTEFC.ASM COLFUL writes C1SETCLR code 0..15 directly.
            // Source PT1 tables need not exist: they are staging resources,
            // not a precondition for writing PC-98 hardware color registers.
            const Pc98Hsb sourceColor{
                static_cast<std::uint16_t>(readVariable(state, "CLRVEW")),
                static_cast<std::uint16_t>(readVariable(state, "CLRCNS")),
                static_cast<std::uint16_t>(readVariable(state, "CLRBRI"))};
            for (std::size_t index = 0; index < 16U; ++index)
                pc98WriteDirectDisplayColor(palette_, index, sourceColor);
            palette_.committedDisplay.revision = nextPc98PaletteRevision(
                palette_.committedDisplay.revision);
            // MOV CLRCDE,0; sixteen C1SETCLR / INC CLRCDE calls.
            // COLFLS invokes this same routine before its wait sequence.
            writeVariable(state, "CLRCDE", 16);
            // DX=2 -> XXDKCMMD (message-entry mode). A symbolic mirror;
            // actual text-renderer mode consumption remains to be audited.
            writeVariable(state, "PM2_PC98_MESSAGE_MODE", 2);
        };
        const auto publishPaletteGlobals = [this, &state](
            const Pc98PaletteTable& table) {
            // PLGET8COL/PLPUT8COL leave CLRCDE equal to the *last shared*
            // PLTNUM word, not hardcoded to default retail color code 7.
            const auto code = palette_.sourceCodeSlots.back();
            writeVariable(state, "CLRCDE", code);
            if (!table.active || !table.hasSourceHsb) return;
            const auto& color = table.sourceHsb[
                asm98::kSourcePaletteCodeOrder.back()];
            writeVariable(state, "CLRVEW", color.hue);
            writeVariable(state, "CLRCNS", color.saturation);
            writeVariable(state, "CLRBRI", color.brightness);
        };
        const auto commitPaletteTable = [this, &state](
            const Pc98PaletteTable& table) {
            if (!table.active || !table.hasSourceHsb) return;
            const auto registers = commitSourceC1PlSet(palette_, table, priorClrRegisters(runtime_));
            writeVariable(state, "PM2_PALETTE_COMMITTED_RECORD", table.record);
            writeVariable(state, "PM2_PALETTE_COMMITTED_VALID", 1);
            writeVariable(state, "CLRCDE", registers.lastCode);
            writeVariable(state, "CLRVEW", registers.lastHsb.hue);
            writeVariable(state, "CLRCNS", registers.lastHsb.saturation);
            writeVariable(state, "CLRBRI", registers.lastHsb.brightness);
        };
        const auto paletteOverlayEndVariable = [](const char* component,
                                                  std::size_t index) {
            return std::string("PM2_EFC14_END_") + component + "_" +
                   std::to_string(index);
        };
        const auto beginPaletteOverlay = [this, &state, &clear,
                                           &commitPaletteTable,
                                           &publishPaletteGlobals,
                                           &paletteOverlayEndVariable]() {
            constexpr int workTableIndex = 3; // PLTEFC.ASM COMN_PLT
            const int startIndex = state.bx;
            const int endIndex = state.cx;
            if (startIndex < 0 || startIndex >= 8 || endIndex < 0 ||
                endIndex >= 8) {
                writeVariable(state, "PM2_EFC14_STATUS", -1);
                videoEffects_.finishEfc();
                clear();
                return false;
            }
            const auto startTable = palette_.tables[
                static_cast<std::size_t>(startIndex)];
            const auto endTable = palette_.tables[
                static_cast<std::size_t>(endIndex)];
            if (!startTable.active || !startTable.hasSourceHsb ||
                !endTable.active || !endTable.hasSourceHsb) {
                // The original expects both palette tables to have been
                // loaded before PLTOL. Keep an uninitialized call inert in
                // headless dispatch, as the other EFC selectors do.
                writeVariable(state, "PM2_EFC14_STATUS", 0);
                videoEffects_.finishEfc();
                clear();
                return false;
            }

            videoEffects_.setOriginalPalette(startTable.sourceHsb);
            commitPaletteTable(startTable); // initial C1PLSET(OLCOLS)
            publishPaletteGlobals(startTable);

            // C1PLGET(start), PLTCPY and PLTCPY_FLOT snapshot the start
            // values before C1PLGET(end). Persist the endpoint in ordinary
            // PM-BASIC variables so a yielded EFC call can resume after a
            // checkpoint even when the endpoint is table 3 itself.
            for (std::size_t index = 0; index < startTable.sourceHsb.size();
                 ++index) {
                const auto& end = endTable.sourceHsb[index];
                writeVariable(state, paletteOverlayEndVariable("H", index),
                              end.hue);
                writeVariable(state, paletteOverlayEndVariable("S", index),
                              end.saturation);
                writeVariable(state, paletteOverlayEndVariable("B", index),
                              end.brightness);
            }
            writeVariable(state, "PM2_EFC14_START_TABLE", startIndex);
            writeVariable(state, "PM2_EFC14_END_TABLE", endIndex);
            writeVariable(state, "PM2_EFC14_STATUS", 1);

            auto& work = palette_.tables[workTableIndex];
            const auto workRevision = nextPc98PaletteRevision(work.revision);
            work = startTable;
            work.record = workTableIndex;
            work.revision = workRevision;

            // PLTOL calls C1PLGET(end) after its initial C1PLSET(start), so
            // these globals hold the endpoint when the first DSPWAIT begins.
            publishPaletteGlobals(endTable);
            clear();
            return true;
        };
        const auto advancePaletteOverlay = [this, &state,
                                            &commitPaletteTable,
                                            &publishPaletteGlobals,
                                            &paletteOverlayEndVariable]() {
            constexpr int workTableIndex = 3;
            constexpr int steps = 20; // PLTEFC.ASM STPDEV
            const auto nextPhase = static_cast<unsigned>(
                videoEffects_.state().phase) + 1U;
            if (nextPhase > static_cast<unsigned>(steps)) {
                throw Error("EFC(14) PLTOL phase exceeds STPDEV");
            }
            const auto start = videoEffects_.state().originalPalette;
            auto& work = palette_.tables[workTableIndex];
            if (!work.active || !work.hasSourceHsb) {
                throw Error("EFC(14) PLTOL work table is unavailable");
            }
            const auto interpolate = [nextPhase](std::uint16_t from,
                                                 std::uint16_t to) {
                // PLTOL calls the same PLTOL_DEV/PLT_MUL WORD pipeline as
                // PLTMIX. The original saves and adds modulo 65536 and
                // performs six *logical* SHR instructions, never signed
                // host arithmetic or saturated clamping.
                return asm98::pltMixComponent(
                    from, to, static_cast<std::uint16_t>(nextPhase)).value();
            };
            for (std::size_t index = 0; index < work.sourceHsb.size(); ++index) {
                const Pc98Hsb end{
                    static_cast<std::uint16_t>(std::clamp(
                        readVariable(state,
                                     paletteOverlayEndVariable("H", index)),
                        0, 65535)),
                    static_cast<std::uint16_t>(std::clamp(
                        readVariable(state,
                                     paletteOverlayEndVariable("S", index)),
                        0, 65535)),
                    static_cast<std::uint16_t>(std::clamp(
                        readVariable(state,
                                     paletteOverlayEndVariable("B", index)),
                        0, 65535))};
                const Pc98Hsb value{
                    interpolate(start[index].hue, end.hue),
                    interpolate(start[index].saturation, end.saturation),
                    interpolate(start[index].brightness, end.brightness)};
                setPc98PaletteEntry(work, index, value);
            }
            work.record = workTableIndex;
            work.revision = nextPc98PaletteRevision(work.revision);
            commitPaletteTable(work); // C1PLPUT + C1PLSET(COMN_PLT)
            publishPaletteGlobals(work);
            videoEffects_.advancePhase();

            if (nextPhase == static_cast<unsigned>(steps)) {
                const auto endIndex = readVariable(state,
                                                   "PM2_EFC14_END_TABLE");
                // PLTOL always executes its final C1PLSET(OLCOLE), even
                // when that aliases COMN_PLT. In the alias case the source
                // writes the final work table again rather than a saved end.
                commitPaletteTable(palette_.tables[
                    static_cast<std::size_t>(std::clamp(endIndex, 0, 7))]);
                publishPaletteGlobals(palette_.tables[
                    static_cast<std::size_t>(std::clamp(endIndex, 0, 7))]);
                return true;
            }
            return false;
        };

        // PLTEFC.ASM FEDIN/FEDOUT/WHTIN/WHTOUT writes CRX* before
        // its FIRST DSPWAIT; after every C1PLPSET it advances CRX* for
        // the NEXT render. The previous implementation updated the globals
        // only as a side effect of drawing, leaving their source-visible
        // state one 2-tick step behind and incorrect at tick zero.
        const auto sourceFadeCrxGlobals = [this](Pc98EfcSelector kind,
                                                 unsigned completedLoops) {
            const int n = static_cast<int>(std::min(completedLoops, 20U));
            int saturation = 100;
            int brightness = 100;
            int white = 0;
            int hue = 0;
            if (kind == Pc98EfcSelector::FadeIn) brightness = n * 5;
            else if (kind == Pc98EfcSelector::FadeOut) brightness = 100 - n * 5;
            else if (kind == Pc98EfcSelector::WhiteIn) {
                saturation = n * 5;
                white = 100 - n * 5;
            } else if (kind == Pc98EfcSelector::WhiteOut) {
                saturation = 100 - n * 5;
                white = n * 5;
            } else if (kind == Pc98EfcSelector::BrightnessIn) {
                brightness = saturation = 50 + std::min(n, 10) * 5;
            } else if (kind == Pc98EfcSelector::BrightnessOut) {
                brightness = saturation = 100 - std::min(n, 10) * 5;
            } else if (kind == Pc98EfcSelector::FastWhite) {
                const int step = std::min(n, 6);
                white = (step <= 3 ? step : 6 - step) * 20;
            } else if (kind == Pc98EfcSelector::ColorBack) {
                hue = std::min(n + 1, 9) * 20;
                white = std::min(n + 1, 9) * 4;
            } else if (kind == Pc98EfcSelector::ColorReturn) {
                hue = 180 - std::min(n + 1, 9) * 20;
                white = 36 - std::min(n + 1, 9) * 4;
            } else if (kind == Pc98EfcSelector::Black) {
                brightness = 0;
            } else if (kind == Pc98EfcSelector::White) {
                white = 100;
            } else if (kind == Pc98EfcSelector::Down50Percent) {
                brightness = saturation = 50;
            } else return;
            runtime_.setVariable("CRXVEW", hue);
            runtime_.setVariable("CRXCNS", saturation);
            runtime_.setVariable("CRXBRI", brightness);
            runtime_.setVariable("CRXWHI", white);
        };
        const auto sourceFadeMessageMode = [this](Pc98EfcSelector kind) {
            if (kind == Pc98EfcSelector::FadeIn ||
                kind == Pc98EfcSelector::WhiteIn ||
                kind == Pc98EfcSelector::WhiteFlash ||
                kind == Pc98EfcSelector::FastWhite ||
                kind == Pc98EfcSelector::Down50Percent)
                runtime_.setVariable("PM2_PC98_MESSAGE_MODE", 0);
            else if (kind == Pc98EfcSelector::FadeOut || kind == Pc98EfcSelector::Black)
                runtime_.setVariable("PM2_PC98_MESSAGE_MODE", 1);
            else if (kind == Pc98EfcSelector::WhiteOut || kind == Pc98EfcSelector::White)
                runtime_.setVariable("PM2_PC98_MESSAGE_MODE", 2);
        };

        const bool sourceTimedEffect =
            selector == Pc98EfcSelector::FadeIn ||
            selector == Pc98EfcSelector::FadeOut ||
            selector == Pc98EfcSelector::WhiteFlash ||
            selector == Pc98EfcSelector::WhiteIn ||
            selector == Pc98EfcSelector::WhiteOut ||
            selector == Pc98EfcSelector::ColorFlash ||
            selector == Pc98EfcSelector::BrightnessIn ||
            selector == Pc98EfcSelector::BrightnessOut ||
            selector == Pc98EfcSelector::ColorBack ||
            selector == Pc98EfcSelector::ColorReturn ||
            selector == Pc98EfcSelector::FastWhite ||
            selector == Pc98EfcSelector::PaletteOverlay;
        // These source routines write their palette after explicit waits.
        // Keep the native pending until each source wait has elapsed.
        // DSPWAIT -> TMVWAT writes VSYNCC, not BASIC TIMER1 (VSYNC2).
        const bool synchronousEffect = interactive_ && sourceTimedEffect;
        if (synchronousEffect) {
            if (!sameEfcCall()) {
                videoEffects_.startEfc(selector, state.sourceScript,
                                       state.sourceLine);
                capturePalette();
                bool overlayStarted = true;
                if (selector == Pc98EfcSelector::PaletteOverlay) {
                    overlayStarted = beginPaletteOverlay();
                } else if (selector == Pc98EfcSelector::ColorFlash) {
                    applyColorFull();
                    clear();
                } else if (selector == Pc98EfcSelector::FastWhite) {
                    light(255);
                } else if (selector == Pc98EfcSelector::BrightnessIn ||
                           selector == Pc98EfcSelector::BrightnessOut ||
                           selector == Pc98EfcSelector::ColorBack ||
                           selector == Pc98EfcSelector::ColorReturn) {
                    clear();
                }
                // FEDIN/FEDOUT first wait, then write the palette. A black
                // incoming frame is established by the caller (e.g. EFC(7)).
                if (selector == Pc98EfcSelector::FadeIn ||
                    selector == Pc98EfcSelector::FadeOut) {
                    dark(0);
                } else if (selector == Pc98EfcSelector::WhiteIn) {
                    light(0);
                } else if (selector == Pc98EfcSelector::WhiteOut) {
                    light(0);
                } else if (selector == Pc98EfcSelector::WhiteFlash) {
                    light(0);
                }
                if (overlayStarted) {
                    sourceFadeCrxGlobals(selector, 0);
                    videoEffects_.setWaitTicks(2);
                } else {
                    runtime_.setVariable("PM2_VSYNC_MAIN_REMAINING", 0);
                    runtime_.setVariable("PM2_VSYNC_MAIN_ACTIVE", 0);
                    hostWaitResumeNative_.clear();
                }
            } else if (readVariable(state, "PM2_VSYNC_MAIN_REMAINING") == 0) {
                const auto phase = videoEffects_.state().phase;
                if (selector == Pc98EfcSelector::FadeIn) {
                    commitEfcPalettePhase();
                    dark(255 - static_cast<int>(phase) * 255 / 20);
                } else if (selector == Pc98EfcSelector::FadeOut) {
                    commitEfcPalettePhase();
                    dark(static_cast<int>(phase) * 255 / 20);
                } else if (selector == Pc98EfcSelector::WhiteIn) {
                    commitEfcPalettePhase();
                    light(255 - static_cast<int>(phase) * 255 / 20);
                } else if (selector == Pc98EfcSelector::WhiteOut) {
                    commitEfcPalettePhase();
                    light(static_cast<int>(phase) * 255 / 20);
                }

                if (selector == Pc98EfcSelector::WhiteFlash) {
                    videoEffects_.advancePhase();
                    const auto pulse = videoEffects_.state().phase;
                    // WHTFLS saves CRX after the normal frame, writes the
                    // white pulse registers, then restores them immediately
                    // after the dark pulse before the next DSPWAIT.
                    constexpr std::array<const char*,4> words{
                        "CRXVEW", "CRXCNS", "CRXBRI", "CRXWHI"};
                    if (pulse % 3U == 1U) {
                        for (const auto* word : words)
                            runtime_.setVariable(std::string("PM2_WHTFLS_SAVED_") + word,
                                                 runtime_.variable(word));
                    }
                    commitEfcPalettePhase();
                    if (pulse % 3U == 2U) {
                        constexpr std::array<int,4> whiteWords{0,10,100,60};
                        for (std::size_t i=0; i<words.size(); ++i)
                            runtime_.setVariable(words[i], whiteWords[i]);
                    } else if (pulse % 3U == 0U) {
                        for (const auto* word : words)
                            runtime_.setVariable(word, runtime_.variable(
                                std::string("PM2_WHTFLS_SAVED_") + word));
                    }
                    if (videoEffects_.state().phase >= 9U) {
                        // WHTFLS writes its third dark pulse after the ninth
                        // wait, then immediately restores table 0 with
                        // C1PLSET without waiting for a tenth timer event.
                        commitPaletteTableZero();
                        clear();
                    }
                    else if (videoEffects_.state().phase % 3U == 2U) light(255);
                    else if (videoEffects_.state().phase % 3U == 0U) dark(255);
                    else clear();
                }

                bool finished = false;
                if (selector == Pc98EfcSelector::PaletteOverlay) {
                    finished = advancePaletteOverlay();
                } else if (selector == Pc98EfcSelector::FadeIn ||
                    selector == Pc98EfcSelector::FadeOut ||
                    selector == Pc98EfcSelector::WhiteIn ||
                    selector == Pc98EfcSelector::WhiteOut) {
                    finished = phase >= 20U;
                } else if (selector == Pc98EfcSelector::WhiteFlash) {
                    finished = videoEffects_.state().phase >= 9U;
                } else if (selector == Pc98EfcSelector::ColorFlash) {
                    videoEffects_.advancePhase();
                    if (videoEffects_.state().phase >= 3U) {
                        commitPaletteTableZero();
                        // COLFLS: C1PLSET(0); XXDKCMMD(0) after 3 DSPWAIT.
                        runtime_.setVariable("PM2_PC98_MESSAGE_MODE", 0);
                        finished = true;
                    }
                } else if (selector == Pc98EfcSelector::BrightnessIn ||
                           selector == Pc98EfcSelector::BrightnessOut ||
                           selector == Pc98EfcSelector::FastWhite) {
                    commitEfcPalettePhase();
                    const auto terminalPhase =
                        selector == Pc98EfcSelector::FastWhite ? 6U : 10U;
                    finished = phase >= terminalPhase;
                    if (selector == Pc98EfcSelector::FastWhite) {
                        light(255 - static_cast<int>(phase <= 3U
                            ? phase * 20U : (6U - phase) * 20U) * 255 / 100);
                    }
                } else if (selector == Pc98EfcSelector::ColorBack ||
                           selector == Pc98EfcSelector::ColorReturn) {
                    if (phase >= 9U) {
                        if (selector == Pc98EfcSelector::ColorBack)
                            commitEfcPalettePhase();
                        else
                            commitPaletteTableZero();
                        finished = true;
                    } else {
                        videoEffects_.advancePhase();
                        commitEfcPalettePhase();
                    }
                }

                if (finished) {
                    sourceFadeMessageMode(selector);
                    videoEffects_.finishEfc();
                    runtime_.setVariable("PM2_VSYNC_MAIN_REMAINING", 0);
                    runtime_.setVariable("PM2_VSYNC_MAIN_ACTIVE", 0);
                    hostWaitResumeNative_.clear();
                } else {
                    if (selector == Pc98EfcSelector::FadeIn ||
                        selector == Pc98EfcSelector::FadeOut ||
                        selector == Pc98EfcSelector::WhiteIn ||
                        selector == Pc98EfcSelector::WhiteOut ||
                        selector == Pc98EfcSelector::BrightnessIn ||
                        selector == Pc98EfcSelector::BrightnessOut ||
                        selector == Pc98EfcSelector::FastWhite) {
                        videoEffects_.advancePhase();
                        sourceFadeCrxGlobals(selector,
                            videoEffects_.state().phase);
                    }
                    // COLBCK/COLRET update CRX before the next DSPWAIT.
                    if (selector == Pc98EfcSelector::ColorBack ||
                        selector == Pc98EfcSelector::ColorReturn)
                        sourceFadeCrxGlobals(selector, videoEffects_.state().phase);
                    videoEffects_.setWaitTicks(2);
                }
            }
            if (videoEffects_.state().active) {
                state.yield = true;
                state.repeatOnYield = true;
                state.yieldReason = "EFC source timer wait";
                runtime_.setVariable("PM2_VSYNC_MAIN_REMAINING",
                                     videoEffects_.state().waitTicks);
                runtime_.setVariable("PM2_VSYNC_MAIN_ACTIVE", 1);
            }
            publish();
            return;
        }

        // EFC 18/19/24/25 toggle a shared IRQ source without resetting the
        // existing PLTOLT phase. Starting a new host EFC here would erase
        // STPTIM/INT_V_COUNT state of an in-progress asynchronous overlap.
        if (selector < Pc98EfcSelector::Palette10On ||
            (selector >= Pc98EfcSelector::InterruptFadeOut &&
             selector <= Pc98EfcSelector::InterruptWhiteOut)) {
            videoEffects_.startEfc(selector, state.sourceScript,
                                   state.sourceLine);
        }
        if (!interactive_ && sourceTimedEffect) {
            capturePalette();
            if (selector == Pc98EfcSelector::PaletteOverlay) {
                if (beginPaletteOverlay()) {
                    for (int step = 0; step < 20; ++step) {
                        if (advancePaletteOverlay()) break;
                    }
                }
                videoEffects_.finishEfc();
            } else if (selector == Pc98EfcSelector::ColorFlash) {
                applyColorFull();
                commitPaletteTableZero();
            } else if (selector == Pc98EfcSelector::ColorReturn) {
                videoEffects_.advancePhase();
                commitPaletteTableZero();
                sourceFadeCrxGlobals(selector, 9);
            } else {
                const unsigned terminalPhase =
                    selector == Pc98EfcSelector::WhiteFlash ? 9U :
                    selector == Pc98EfcSelector::FastWhite ? 6U :
                    (selector == Pc98EfcSelector::ColorBack ? 9U :
                     (selector == Pc98EfcSelector::BrightnessIn ||
                      selector == Pc98EfcSelector::BrightnessOut ? 10U : 20U));
                for (unsigned phase = 0; phase < terminalPhase; ++phase)
                    videoEffects_.advancePhase();
                commitEfcPalettePhase();
                if (selector == Pc98EfcSelector::WhiteFlash)
                    commitPaletteTableZero();
                sourceFadeCrxGlobals(selector, terminalPhase);
                sourceFadeMessageMode(selector);
            }
        }
        if (selector == Pc98EfcSelector::Black ||
            selector == Pc98EfcSelector::White ||
            selector == Pc98EfcSelector::Down50Percent) {
            capturePalette();
            sourceFadeCrxGlobals(selector, 0);
            commitEfcPalettePhase();
            sourceFadeMessageMode(selector);
        }
        if (selector == Pc98EfcSelector::NormalColor) {
            // NORMIN: C1PLSET(0) walks the shared PLTNUM by PALET slot,
            // then XXDKCMMD(0) executes separately from FAR_DKCMMD.
            commitPaletteTableZero();
            writeVariable(state, "PM2_PC98_MESSAGE_MODE", 0);
        }
        if (selector == Pc98EfcSelector::ColorFull)
            applyColorFull();
        if (selector == Pc98EfcSelector::ColorFlash)
            writeVariable(state, "PM2_PC98_MESSAGE_MODE", 0);

        switch (state.ax) {
        case 0:  // restore normal display
        case 16: // restore normal colour after palette/effect work
            clear();
            break;
        case 1:  // fade out
        case 7:  // blackout
            dark(255);
            break;
        case 2:  // WHTFLS returns to the normal palette.
        case 3:  // WHTIN returns from white to the normal palette.
            clear();
            break;
        case 4:  // WHTOUT completes at white.
        case 8:  // WHITE
            light(255);
            break;
        case 5:  // color flash restores palette record zero.
        case 6:  // fill the active palette from CLRVEW/CLRCNS/CLRBRI.
        case 9:  // brightness fifty to normal.
        case 11: // rotate hue and return to the source record.
        case 12: // return hue to the source record.
        case 13: // fast white flash restores the source palette.
            clear();
            break;
        case 10: // brightness fifty down.
            dark(128);
            break;
        case 17: // half contrast and half brightness
            dark(128);
            break;
        case 14: // PLTOL commits its start/work/end palettes above.
            clear();
            break;
        case 18: // PLTINT_P10_ON
            runtime_.setVariable("PM2_PC98_PALETTE_P10_ATTACHED", 1);
            runtime_.setVariable("PM2_PC98_PALETTE_IRQ_ATTACHED", 1);
            clear();
            break;
        case 19: // PLTINT_P10_OFF
            applyP10Off(state);
            clear();
            break;
        case 20: // PLTINT_FO: asynchronous fade-out
        case 21: // PLTINT_FI: asynchronous fade-in
        case 22: // PLTINT_WI: asynchronous white-in
        case 23: { // PLTINT_WO: asynchronous white-out
            capturePalette();
            prepareInterruptEfcPaletteTransition();
            // PLTF_IN_SET/OUT_SET and PLTINTSW both set message mode
            // immediately, not when the asynchronous overlap completes.
            writeVariable(state, "PM2_PC98_MESSAGE_MODE",
                selector == Pc98EfcSelector::InterruptFadeOut ? 1 :
                selector == Pc98EfcSelector::InterruptWhiteOut ? 2 : 0);
            // PLTINTSW resets INT_V_COUNT, NOT the persistent interval.
            // WIDMUSYA's PLTINTSPD(4) can leave it at five ticks.
            videoEffects_.setWaitTicks(std::max(1, runtime_.variable(
                "PM2_PC98_PALETTE_INTERVAL") & 7));
            runtime_.setVariable("PM2_PC98_PALETTE_IRQ_ATTACHED", 1);
            if (selector == Pc98EfcSelector::InterruptFadeOut) dark(255);
            else if (selector == Pc98EfcSelector::InterruptWhiteOut) light(0);
            else if (selector == Pc98EfcSelector::InterruptWhiteIn) light(255);
            else light(96);
            break;
        }
        case 24: // PLTINT_P567_ON: attach the original palette IRQ path
            if (runtime_.variable("PM2_PC98_PALETTE_567_ATTACHED") == 0) {
                const auto& variables = runtime_.numericVariables();
                constexpr std::array<int, 3> entries{5, 6, 7};
                constexpr std::array<int, 3> brightness{100, 79, 79};
                constexpr std::array<int, 3> steps{-3, -3, 3};
                constexpr std::array<int, 3> counts{10, 3, 7};
                for (std::size_t index = 0; index < entries.size(); ++index) {
                    const auto suffix = std::to_string(entries[index]);
                    const auto brightnessName = "PM2_PC98_P567_BRI" + suffix;
                    const auto stepName = "PM2_PC98_P567_STEP" + suffix;
                    const auto countName = "PM2_PC98_P567_COUNT" + suffix;
                    if (!variables.contains(brightnessName))
                        runtime_.setVariable(brightnessName, brightness[index]);
                    if (!variables.contains(stepName))
                        runtime_.setVariable(stepName, steps[index]);
                    if (!variables.contains(countName))
                        runtime_.setVariable(countName, counts[index]);
                }
            }
            {
                // PLTINT_P567_PLTSET is three unconditional C1SETCLR
                // calls followed by C1CLRVSET, including without a PT1 table.
                constexpr std::array<int, 3> entries{5, 6, 7};
                for (std::size_t index = 0; index < entries.size(); ++index) {
                    const auto brightnessName = "PM2_PC98_P567_BRI" +
                        std::to_string(entries[index]);
                    pc98WriteDirectDisplayColor(
                        palette_, static_cast<std::size_t>(entries[index]),
                        Pc98Hsb{220U, 20U,
                                static_cast<std::uint16_t>(std::clamp(
                                    runtime_.variable(brightnessName),
                                    0, 100))});
                }
                palette_.committedDisplay.revision = nextPc98PaletteRevision(
                    palette_.committedDisplay.revision);
            }
            writeVariable(state, "CLRCDE", 8);
            writeVariable(state, "CLRVEW", 220);
            writeVariable(state, "CLRCNS", 20);
            writeVariable(state, "CLRBRI",
                          runtime_.variable("PM2_PC98_P567_BRI7"));
            runtime_.setVariable("PM2_PC98_PALETTE_IRQ_ATTACHED", 1);
            runtime_.setVariable("PM2_PC98_PALETTE_567_ATTACHED", 1);
            clear();
            break;
        case 25: // PLTINT_P567_OFF: detach and leave P567 at its current state
            runtime_.setVariable("PM2_PC98_PALETTE_IRQ_ATTACHED", 0);
            runtime_.setVariable("PM2_PC98_PALETTE_567_ATTACHED", 0);
            clear();
            break;
        default:
            // Exhaustive retail scan contains only the cases above.  Unknown
            // selectors fail closed instead of inheriting old donor guesses.
            throw Error("EFC function is outside supported retail source dispatch");
        }
        // PLTINT_P10_ON/OFF and PLTINT_P567_ON/OFF only toggle INTPLT's
        // flag/timer. Neither modifies STPOFF, STPTIM or the PLTOLT work
        // state; disabling TMVPLT pauses the overlap without erasing it.
        // Only synchronous EFC selectors (0..17) replace the active effect.
        if (selector < Pc98EfcSelector::Palette10On) {
            videoEffects_.finishEfc();
        }
        publish();
    });

    nativeApi_.registerFunction("WWANIME", [this](PmBasicAbiState& state) {
        const auto function = static_cast<std::uint16_t>(state.ax);
        const bool timed = function == 4 || function == 5;
        // PUTBG/V2TOCRTCOPY start VSYNC7 before drawing and wait after it.
        // Retry only the wait, not the raster operation or timer setup.
        if (timed && state.retryingPendingCall) {
            if (readVariable(state, "PM2_TIMER7_REMAINING") > 0 && interactive_) {
                state.yield = true;
                state.repeatOnYield = true;
                state.yieldReason = "WWANIME Timer7 wait";
                return;
            }
            if (hostWaitResumeNative_ == "WWANIME") hostWaitResumeNative_.clear();
            return;
        }
        // PT_VRAM_ID_ALL_ASSIGN runs even for an out-of-range selector.
        patternDrawTarget_ = false;
        writeVariable(state, "PM2_PIC_DRAW_TARGET", 0);
        writeVariable(state, "PM2_PIC_COPY_DEST_VIRTUAL", 0);
        // WIDANIME writes WIDTYPE from BX before every selector dispatch.
        // This selects ARA002 versus ARA003 even when the operation does not
        // reopen or relocate the visible window.
        anime_.windowType = static_cast<std::uint16_t>(state.bx);
        // WIDANIME_JMP bounds check is unsigned WORD, after WIDTYPE store.
        if (function < 1 || function > 17) {
            writeVariable(state, "PM2_ANIME_TYPE", anime_.windowType);
            return;
        }
        // Host bounds checking for dispatch that could index geometry tables.
        if (anime_.windowType > 2) throw Error("WWANIME window type is outside 0..2");
        // PICTUER LOADPAT_BANKNUM is independent of PM-BASIC MY_PUT_BANK.
        const auto loadBank = [&]() { return readVariable(state, "PM2_PICTUER_LOAD_BANK"); };
        const auto setLoadBank = [&](int bank) {
            writeVariable(state, "PM2_PICTUER_LOAD_BANK", bank);
            anime_.bank = bank;
        };
        const auto resource = [&]() -> std::string {
            if (state.callOrigin == PmBasicAbiCallOrigin::Source) {
                if (!state.readGuestByte) throw Error("WWANIME requires guest DATA");
                std::string value;
                const auto address = static_cast<std::uint16_t>(state.si);
                for (unsigned i = 0; i < 32U; ++i) {
                    const auto byte = state.readGuestByte(static_cast<std::uint16_t>(address + i));
                    if (byte < 0x20U) break;
                    value.push_back(static_cast<char>(byte));
                }
                return value;
            }
            if (!state.stringArguments.empty() && !state.stringArguments.front().empty()) {
                return state.stringArguments.front();
            }
            return readStringVariable(state, "SI");
        };
        const auto setTypeGeometry = [this](std::int32_t type) {
            if (type < 0 || type > 2) {
                throw Error("WWANIME window type is outside 0..2");
            }
            // ANIME_WID_OPEN_NO_FRM latches BASE_XX/YY. Subsequent calls
            // can select a different WIDTYPE without reopening the window.
            anime_.openedWindowType = type;
            if (type == 0) {
                anime_.xBytes = 4;
                anime_.y = 200;
                anime_.widthBytes = 40;
                anime_.height = 128;
            } else {
                anime_.xBytes = 13;
                anime_.y = 64;
                anime_.widthBytes = 54;
                anime_.height = 180;
            }
            // ANIME_WID_OPEN_NO_FRM resets MOVOFS and MOVSIZ on every open.
            anime_.cropXBytes = 0;
            anime_.cropY = 0;
            anime_.cropWidthBytes = anime_.widthBytes;
            anime_.cropHeight = anime_.height;
        };
        const auto publish = [this, &state]() {
            anime_.sourceScript = state.sourceScript;
            anime_.sourceLine = state.sourceLine;
            writeVariable(state, "PM2_ANIME_ACTIVE", anime_.active ? 1 : 0);
            writeVariable(state, "PM2_ANIME_FUNCTION", anime_.operation);
            writeVariable(state, "PM2_ANIME_TYPE", anime_.windowType);
            writeVariable(state, "PM2_ANIME_BANK", anime_.bank);
            writeVariable(state, "PM2_ANIME_X", anime_.xBytes);
            writeVariable(state, "PM2_ANIME_Y", anime_.y);
            writeVariable(state, "PM2_ANIME_WIDTH", anime_.widthBytes);
            writeVariable(state, "PM2_ANIME_HEIGHT", anime_.height);
            writeVariable(state, "PM2_ANIME_CROP_X", anime_.cropXBytes);
            writeVariable(state, "PM2_ANIME_CROP_Y", anime_.cropY);
            writeVariable(state, "PM2_ANIME_CROP_WIDTH", anime_.cropWidthBytes);
            writeVariable(state, "PM2_ANIME_CROP_HEIGHT", anime_.cropHeight);
            writeVariable(state, "PM2_ANIME_PATTERN_X", anime_.lastPatternXBytes);
            writeVariable(state, "PM2_ANIME_PATTERN_Y", anime_.lastPatternY);
            writeVariable(state, "PM2_ANIME_PATTERN_RECORD", anime_.lastPatternRecord);
            writeVariable(state, "PM2_ANIME_PRESENT_MODIFIER", anime_.presentModifier);
            writeVariable(state, "PM2_ANIME_PIXEL_COUNT",
                          static_cast<std::int32_t>(anime_.presentedPixels.size()));
            writeVariable(state, "PM2_ANIME_VISIBLE_PIXELS",
                          static_cast<std::int32_t>(std::count_if(
                              anime_.presentedAlpha.begin(), anime_.presentedAlpha.end(),
                              [](std::uint8_t alpha) { return alpha != 0U; })));
            writeStringVariable(state, "PM2_ANIME_BACKGROUND_RESOURCE",
                                anime_.backgroundResource);
            writeStringVariable(state, "PM2_ANIME_SOURCE_SCRIPT", anime_.sourceScript);
            writeVariable(state, "PM2_ANIME_SOURCE_LINE",
                          static_cast<std::int32_t>(anime_.sourceLine));
        };
        const auto drawAnimeFrame = [this, &state]() {
            Pc98VideoFrameAssets assets;
            std::string diagnostic;
            if (pc98VisualCatalog_ != nullptr) {
                for (std::size_t corner = 0; corner < 4U; ++corner) {
                    assets.thinCorners[corner] =
                        pc98VisualCatalog_->thinFrameCorner(corner);
                    assets.multiCorners[corner] =
                        pc98VisualCatalog_->multiSelectFrameCorner(corner);
                }
                diagnostic = pc98VisualCatalog_->frameCornerDiagnostic();
            }
            const Pc98TextWindowRect frame{
                anime_.xBytes - 1, anime_.y - 8,
                anime_.widthBytes + 2, anime_.height + 16};
            (void)Pc98VideoWid::drawGawaFrame(
                video_.legacyWritePage(), frame, false, assets, false);
            selectedPatternBank_ = 15;
            video_.legacyWritePage().selectedBank = 15;
            writeVariable(state,"PM2_PTBK_BANK",15);
            writeVariable(state, "PM2_PICTUER_NUM", 72); // PT_P_KAZARI, last corner
            writeVariable(state, "PM2_ANIME_FRAME_LAST_ERROR",
                          diagnostic.empty() ? 0 : 1);
            writeStringVariable(state, "PM2_ANIME_FRAME_LAST_ERROR_TEXT",
                                diagnostic);
        };

        // W_TIME_BG/W_TIME_CRT are initially 5, then 2 after any open.
        if (function == 1 || function == 14 || function == 16)
            writeVariable(state, "PM2_ANIME_TIMING_CONFIGURED", 1);
        if (timed) {
            const int ticks = interactive_ ?
                (readVariable(state, "PM2_ANIME_TIMING_CONFIGURED") != 0 ? 2 : 5) : 0;
            writeVariable(state, "PM2_TIMER7_REMAINING", ticks);
            writeVariable(state, "PM2_TIMER7_ACTIVE", ticks != 0 ? 1 : 0);
        }
        anime_.operation = function;
        writeVariable(state, "PM2_WWANIME_FUNCTION", function);
        writeVariable(state, "PM2_WWANIME_ARG1", state.bx);
        writeVariable(state, "PM2_WWANIME_ARG2", state.cx);
        writeVariable(state, "PM2_WWANIME_ARG3", state.dx);
        // Original WIDANIME.ASM 4/5/7/13/17 write only raster pixels.
        // Opt-in logic-only test skips them: NOT graphics/VRAM equivalence.
        if (logicOnlyRasterSkipForTesting_ && !interactive_ &&
            (function == 4 || function == 5 || function == 7 ||
             function == 13 || function == 17)) {
            anime_.active = true;
            writeVariable(state, "PM2_LOGIC_ONLY_RASTER_SKIPS",
                          readVariable(state, "PM2_LOGIC_ONLY_RASTER_SKIPS") + 1);
            publish();
            return;
        }
        switch (function) {
        case 1: // WID_ANIME_OPEN
            setTypeGeometry(state.bx);
            anime_.sourceRasterized = false;
            // WIDANIME::ANIME_WID_OPEN saves live VRAM before drawing the
            // small frame. Reopening never restores the previous backup.
            if (anime_.windowType == 0) {
                if (!captureAnimeSmallWindowBackup()) {
                    throw Error("WWANIME small-window BACKSAVE failed");
                }
                // The original WIDANIME stores the 42x144 BACKSAVE rectangle
                // in ARA002 at BASE_XX2/BASE_YY2 (0,200), not in PARTBUF.
                writeVariable(state, "PM2_ANIME_BACKUP_RECORD", 0);
                writeVariable(state, "PM2_ANIME_BACKUP_ACTIVE", 1);
            }
            drawAnimeFrame();
            anime_.active = true;
            anime_.bank = loadBank();
            anime_.lastPatternRecord = -1;
            anime_.presentModifier = 0;
            anime_.cropXBytes = 0;
            anime_.cropY = 0;
            anime_.cropWidthBytes = anime_.widthBytes;
            anime_.cropHeight = anime_.height;
            break;
        case 2: // WID_ANIME_CLOSE
            // Original BACKLOAD is unconditional; ARA retains the saved pixels.
            restoreAnimeWindowBackup();
            writeVariable(state, "PM2_ANIME_BACKUP_ACTIVE", 0);
            anime_.active = false;
            anime_.sourceRasterized = false;
            anime_.lastPatternRecord = -1;
            std::fill(anime_.presentedPixels.begin(), anime_.presentedPixels.end(), 0U);
            std::fill(anime_.presentedAlpha.begin(), anime_.presentedAlpha.end(), 0U);
            break;
        case 3: { // picture/background load; also seeds bank 0 record numbering
            const auto name = resource();
            setLoadBank(0);
            if (!loadAnimePattern(state, 0, name, false)) {
                throw Error("WWANIME picture load failed");
            }
            // PICLOAD loads records only; it does not compose or clear the ARA.
            anime_.backgroundResource = readStringVariable(state, "PM2_ANIME_PATTERN_RESOURCE");
            anime_.active = true;
            break;
        }
        case 4: { // copy loaded background to the ARA work page
            if (validPatternBank(loadBank())) {
                selectedPatternBank_ = loadBank();
                video_.legacyWritePage().selectedBank = selectedPatternBank_;
                writeVariable(state,"PM2_PTBK_BANK",selectedPatternBank_);
            }
            writeVariable(state, "PM2_PICTUER_NUM", 0);
            resetAnimeWorkingFrame(loadBank());
            anime_.active = true;
            break;
        }
        case 5: { // publish work-page crop to the visible animation window
            presentAnimeCrop();
            anime_.sourceRasterized = true;
            anime_.active = true;
            break;
        }
        case 6: { // PT_PATTERN_LDA uses the resident LOADPAT_BANKNUM
            const auto name = resource();
            if (!loadAnimePattern(state, loadBank(), name, true)) {
                throw Error("WWANIME pattern add-load failed");
            }
            anime_.active = true;
            break;
        }
        case 7: { // ordinary APUT uses resident LOADPAT_BANKNUM
            IndexedAnimeAraRasterCache workPage(video_, anime_);
            if (!blitAnimePattern(state, loadBank(), state.cx, state.dx, state.si)) {
                throw Error("WWANIME pattern put failed");
            }
            anime_.active = true;
            break;
        }
        case 8: { // BACK_ARA002_TO_BANK6: capture source ARA window into bank 6
            const auto type = anime_.windowType;
            const int sourceY = anime_.openedWindowType == 0 ? 200 : 0;
            const int widthBytes = anime_.widthBytes + 2;
            const int height = anime_.height + 16;
            auto surface = animeIndexedAraSurface(video_, type);
            // KS2TBL #6 is TEXTBUF[32800..TEXT_END], not PARTBUF.
            // C1PATCLR precedes C1PATGTA: replacing this capture must not
            // allocate beside its old contents or compete with other banks.
            selectedPatternBank_ = 6;
            video_.legacyWritePage().selectedBank = 6;
            writeVariable(state,"PM2_PTBK_BANK",6);
            auto& bank = patternBanks_[6];
            const auto generation = bank.generation ==
                std::numeric_limits<std::uint64_t>::max() ? 1U : bank.generation + 1U;
            bank = PatternBank{};
            bank.generation = generation;
            constexpr std::size_t capacity = 32700U;
            const auto planeSize = static_cast<std::size_t>(widthBytes) * height;
            if (12U + 4U * planeSize + 2U > capacity ||
                widthBytes * 8 > static_cast<int>(surface.width()) ||
                sourceY + height > static_cast<int>(surface.height())) {
                writeVariable(state, "PM2_ANIME_BANK6_RECORD", -1);
                setPatternOperationError(state, "WWANIME bank 6 TEXTBUF capture exceeds capacity or ARA bounds");
                break;
            }
            Pt1File captured;
            captured.image.width = 640;
            captured.image.height = 400;
            captured.image.pixels.assign(640U * 400U, 0U);
            captured.image.alpha.assign(640U * 400U, 0U);
            Pt1Part part;
            part.attribute = Pt1Attribute::Uncompressed;
            part.rawAttribute = 1;
            part.x = 0;
            part.y = static_cast<std::uint16_t>(sourceY);
            part.widthBytes = static_cast<std::uint16_t>(widthBytes);
            part.height = static_cast<std::uint16_t>(height);
            part.data.assign(planeSize * 4U, 0U);
            for (int dy = 0; dy < height; ++dy) {
                for (int x = 0; x < widthBytes * 8; ++x) {
                    const auto pixel = surface.pixelAt(Pc98PixelX{static_cast<std::uint32_t>(x)},
                                                        static_cast<std::uint32_t>(sourceY + dy));
                    const auto dst = static_cast<std::size_t>(sourceY + dy) * 640U + x;
                    captured.image.pixels[dst] = pixel;
                    captured.image.alpha[dst] = 255U;
                    for (unsigned plane = 0; plane < 4; ++plane) {
                        if (pixel & (1U << plane))
                            part.data[plane * planeSize + static_cast<std::size_t>(x / 8) * height + dy]
                                |= static_cast<std::uint8_t>(0x80U >> (x % 8));
                    }
                }
            }
            captured.parts.push_back(std::move(part));
            bank.files.push_back(std::move(captured));
            bank.resources.push_back("WWANIME_BACK_ARA002_TO_BANK6");
            bank.legacyCapturedFiles.insert(0U);
            bank.records.push_back(PatternRecord{0U, 0});
            writeVariable(state, "PM2_PT_LAST_ERROR", 0);
            writeStringVariable(state, "PM2_PT_LAST_ERROR_TEXT", {});
            writeVariable(state, "PM2_ANIME_BANK6_RECORD", 0);
            anime_.active = true;
            break;
        }
        case 9: { // ANIME_WID_CLOSE_BANK6 -> C1PATBNK(6), C1PATPTX(NUM)
            selectedPatternBank_ = 6;
            video_.legacyWritePage().selectedBank = 6;
            writeVariable(state,"PM2_PTBK_BANK",6);
            auto draw = state;
            draw.ax = anime_.xBytes - 1;
            draw.bx = anime_.y - 8;
            draw.cx = static_cast<std::uint16_t>(readVariable(state,"PM2_PICTUER_NUM"));
            // An absent record returns internally; do not substitute zero.
            blitPattern(draw,false,false,0);
            anime_.active = false;
            anime_.lastPatternRecord = -1;
            std::fill(anime_.presentedPixels.begin(), anime_.presentedPixels.end(), 0U);
            std::fill(anime_.presentedAlpha.begin(), anime_.presentedAlpha.end(), 0U);
            break;
        }
        case 10: { // retail: type, source x/y, width/height
            // The type argument identifies the WIDANIME target but does not
            // reopen or relocate it.  SSEV023 uses op16 to set (20,110) and
            // immediately follows with op10(0,0,0,40,128); resetting the
            // default geometry here would destroy that explicit origin.
            const auto width = state.si;
            const auto height = state.di;
            if (state.cx < 0 || state.dx < 0 || width < 0 || height < 0 ||
                state.cx + width > 80 || state.dx + height > 400) {
                throw Error("WWANIME crop rectangle is outside private VRAM");
            }
            anime_.cropXBytes = state.cx;
            anime_.cropY = state.dx;
            anime_.cropWidthBytes = width;
            anime_.cropHeight = height;
            break;
        }
        case 11: { // retail: type, resource, bank
            const auto name = resource();
            const auto bank = state.cx;
            // BK_PICLOAD loads a pattern bank only; keep PUTBG and origin.
            setLoadBank(bank);
            const bool loaded = loadAnimePattern(state, bank, name, false);
            setLoadBank(0);
            if (!loaded) {
                throw Error("WWANIME bank picture load failed");
            }
            anime_.active = true;
            break;
        }
        case 12: { // bank-selected animation pattern add-load
            const auto name = resource();
            const auto bank = state.cx;
            setLoadBank(bank);
            const bool loaded = loadAnimePattern(state, bank, name, true);
            setLoadBank(0);
            if (!loaded) {
                throw Error("WWANIME bank pattern load failed");
            }
            anime_.active = true;
            break;
        }
        case 13: { // bank-selected APUT: CX=bank, DX=x, SI=y, DI=record
            IndexedAnimeAraRasterCache workPage(video_, anime_);
            // WIDANIME's BK_ANIME_PTN_PUT ignores C1PATPTX's AX=1 result for
            // a missing/end-of-bank record. Keep the diagnostic projection
            // from blitAnimePattern, but do not turn this source return into a
            // fatal script fault; retail flows can request a stale face-bank
            // record before their next ANM_PTN_LOAD_NABE refresh.
            setLoadBank(state.cx);
            const bool drawn = blitAnimePattern(state, state.cx, state.dx, state.si, state.di);
            setLoadBank(0);
            if (!drawn &&
                readStringVariable(state, "PM2_PT_LAST_ERROR_TEXT") !=
                    "WWANIME pattern record is outside bank") {
                throw Error("WWANIME bank pattern put failed");
            }
            anime_.active = true;
            break;
        }
        case 14: // retail type-only location/open preset
            setTypeGeometry(state.bx);
            anime_.active = true;
            break;
        case 16: // PC-98 retail explicit location-open: type, x, y
            setTypeGeometry(state.bx);
            if (state.cx < 0 || state.cx > 80 || state.dx < 0 || state.dx > 400) {
                throw Error("WWANIME explicit origin is outside PC-98 surface");
            }
            anime_.xBytes = state.cx;
            anime_.y = state.dx;
            drawAnimeFrame();
            anime_.active = true;
            break;
        case 15: { // type, srcX, srcY, dstX, dstY, width, height
            IndexedAnimeAraRasterCache workPage(video_, anime_);
            copyAnimeWorkingRect(state.cx, state.dx, state.si, state.di,
                                 state.bp, state.es);
            workPage.refreshWorkingPixels();
            anime_.active = true;
            break;
        }
        case 17: // type, 0,0,0, present/copy modifier
        {
            IndexedAnimeAraRasterCache workPage(video_, anime_);
            setLoadBank(state.cx);
            const bool drawn = blitAnimePattern(state, state.cx, state.dx, state.si, state.di, true);
            setLoadBank(0);
            if (!drawn) {
                throw Error("WWANIME bank offset masked put failed");
            }
            anime_.active = true;
            break;
        }
        default:
            throw Error("WWANIME function is outside supported retail source dispatch");
        }
        publish();
        if (timed && interactive_ && readVariable(state, "PM2_TIMER7_REMAINING") > 0) {
            state.yield = true;
            state.repeatOnYield = true;
            state.yieldReason = "WWANIME Timer7 wait";
        }
    });

}

} // namespace pm2
