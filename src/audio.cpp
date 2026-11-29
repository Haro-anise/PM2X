#include "pm2/audio.hpp"

#include <algorithm>

namespace pm2 {

bool SourceAudioCapabilities::supportsMusicMode(int mode) const noexcept {
    switch (mode) {
    case 0: return mt32Ready;
    case 1: return gmReady;
    case 2: return fmReady;
    default: return false;
    }
}

std::string SourceAudioCapabilities::unavailableReason(int mode) const {
    switch (mode) {
    case 0: return mt32Diagnostic;
    case 1: return gmDiagnostic;
    case 2: return fmDiagnostic;
    default: return "invalid source audio mode " + std::to_string(mode);
    }
}

SourceAudioCapabilities detectSourceAudioCapabilities(
    const SourceAudioBackendProbe& fm,
    const SourceAudioBackendProbe& mt32,
    const SourceAudioBackendProbe& gm) {
    const auto ready = [](const SourceAudioBackendProbe& probe) {
        return probe.outputReady && probe.synthesizerReady &&
               probe.initResourceReady && probe.sourceSequenceReady;
    };
    const auto diagnostic = [](const SourceAudioBackendProbe& probe,
                               const char* name) {
        if (!probe.diagnostic.empty()) return probe.diagnostic;
        return std::string(name) +
               " backend did not pass output, synth, init-resource, and source-sequence checks";
    };

    SourceAudioCapabilities result;
    result.fmReady = ready(fm);
    result.mt32Ready = ready(mt32);
    result.gmReady = ready(gm);
    result.fmDiagnostic = result.fmReady ? std::string{} : diagnostic(fm, "FM/PMD + OPNA");
    result.mt32Diagnostic = result.mt32Ready ? std::string{} : diagnostic(mt32, "MT-32");
    result.gmDiagnostic = result.gmReady ? std::string{} : diagnostic(gm, "GM");
    return result;
}

std::string numberedMusicResource(int number, int musicMode) {
    // DMUSIC.ASM MUSIC_FLNSET/PAT_FLNSET: FM .M, MT .MMD, GM G*.MMD.
    // Valid numbers are enforced rather than allowing fabricated resource names.
    if (musicMode < 0 || musicMode > 2 || number < 1) return {};
    const std::string extension = musicMode == 2 ? ".M" : ".MMD";
    if (number >= 1000) {
        if (number > 1007) return {};
        return "B" + std::to_string(number - 1000) +
               (musicMode == 1 ? "G" : "") + extension;
    }
    if (number > 31) return {};
    return (musicMode == 1 ? "G" : "P") + std::to_string(number) + extension;
}

StartupAudioMenu startupAudioMenu(std::string_view packed,
                                  const SourceAudioCapabilities& capabilities) {
    StartupAudioMenu result{std::string(packed), {}};
    // START.TXT:80 and :98 only. The ASCII discriminators survive Shift-JIS.
    // The preceding MIDI use/no-use selector is intentionally untouched.
    std::vector<std::string_view> labels;
    for (std::size_t begin = 0;;) {
        const auto end = packed.find(',', begin);
        labels.push_back(packed.substr(begin, end == std::string_view::npos
                                              ? end : end - begin));
        if (end == std::string_view::npos) break;
        begin = end + 1;
    }
    if (labels.size() != 2 && labels.size() != 3) return result;
    const auto mt = labels.size() - 2;
    if (labels[mt].find("MT-32") == std::string_view::npos ||
        labels[mt + 1].find("GENERAL MIDI") == std::string_view::npos)
        return result;
    std::string filtered;
    for (std::size_t i = 0; i < labels.size(); ++i) {
        const int mode = i < mt ? 2 : i == mt ? 0 : 1;
        if (!capabilities.supportsMusicMode(mode)) continue;
        if (!filtered.empty()) filtered += ',';
        filtered.append(labels[i]);
        result.sourceIndices.push_back(static_cast<int>(i));
    }
    // Normally PARC(5) prevents reaching the type menu without a backend.
    // Preserve original indices if restoring an incompatible old checkpoint;
    // do not invent a choice or map the original script to an empty menu.
    if (!result.sourceIndices.empty()) result.packed = std::move(filtered);
    return result;
}

bool AudioCommandConsumer::consume(const RetailAudioState& state,
                                   AudioService& service) {
    if (state.serial == 0 || state.serial <= lastSerial_) {
        return false;
    }
    // A checkpoint/session boundary is handled explicitly by reconcile.
    // Ordinary screen-owner transitions do not reset this audio stream.
    lastSerial_ = state.serial;
    switch (state.command) {
    case RetailAudioCommandKind::None:
        return false;
    case RetailAudioCommandKind::PlayNumber:
    case RetailAudioCommandKind::PlayNamed:
        service.setMusicMode(state.musicMode);
        service.playMusic(state.currentResource);
        return true;
    case RetailAudioCommandKind::Stop:
        service.stopMusic();
        return true;
    case RetailAudioCommandKind::Fade:
        service.fadeMusic();
        return true;
    case RetailAudioCommandKind::Effect:
        service.playEffect(state.lastEffect);
        return true;
    case RetailAudioCommandKind::SetMode:
        // MUSIC(3)/(4) start the resident drivers, including repeated setup.
        // MUSIC(7) only selects the MIDI sound unit, not driver startup.
        if (state.lastMusicOperation == 3) service.setupSourceDriver(2);
        else if (state.lastMusicOperation == 4) service.setupSourceDriver(0);
        service.setMusicMode(state.musicMode);
        return true;
    case RetailAudioCommandKind::ResetSourceDriver:
        service.setMusicMode(state.musicMode);
        service.resetSourceDriver(state.musicMode);
        return true;
    case RetailAudioCommandKind::InitializeSourceMidi:
        service.setMusicMode(state.musicMode);
        service.initializeSourceMidi(state.musicMode, state.currentResource);
        return true;
    }
    return false;
}

void AudioCommandConsumer::reconcile(const RetailAudioState& state,
                                     AudioService& service) {
    lastSerial_ = state.serial;
    service.setMusicMode(state.musicMode);
    service.resetSession(state.musicMode);
    // MIDI initialization is persistent driver state, not the current song.
    // Checkpoints contain the selected mode, not the synth instance or PCM.
    if ((state.musicMode == 0 || state.musicMode == 1) &&
        (state.midiInitialized || state.playing ||
         state.command == RetailAudioCommandKind::InitializeSourceMidi)) {
        service.initializeSourceMidi(state.musicMode,
            state.musicMode == 0 ? "INITMT.MMD" : "INITGM.MMD");
    }
    if (state.playing && !state.currentResource.empty()) {
        service.playMusic(state.currentResource);
        if (state.fading) {
            service.fadeMusicForTicks(state.fadeTicksRemaining);
        }
    } else {
        service.stopMusic();
    }
}

} // namespace pm2
