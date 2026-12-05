#include "pm2/sdl_audio.hpp"
#ifdef PM2X_R36S_PORT
#include "pm2/r36s_output_gain.hpp"
#endif
#include "pm2/fluid_gm.hpp"
#include "pm2/mmd_player.hpp"
#include "pm2/mt32_synth.hpp"

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <cctype>
#include <cmath>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string_view>
#include <utility>
#include <chrono>


namespace pm2 {

namespace {

bool isDriverInitializationResource(const std::string& logicalName) {
    const auto separator = logicalName.find_last_of("/\\");
    auto basename = logicalName.substr(separator == std::string::npos ? 0U : separator + 1U);
    const auto extension = basename.rfind('.');
    if (extension != std::string::npos) basename.resize(extension);
    std::transform(basename.begin(), basename.end(), basename.begin(), [](unsigned char c) {
        return static_cast<char>(std::toupper(c));
    });
    return basename == "INITMT" || basename == "INITGM";
}

} // namespace

SdlAudioService::SdlAudioService(const ResourceProvider& resources)
    : resources_(resources) {}
SdlAudioService::~SdlAudioService() { shutdown(); }

bool SdlAudioService::initialize() {
    std::lock_guard lock(mutex_);
    if (available()) return true;
    SDL_AudioSpec desired{};
    desired.freq = 44100;
    desired.format = AUDIO_S16SYS;
    desired.channels = 2;
    desired.samples = 1024;
    desired.callback = nullptr;
    desired.userdata = nullptr;
#ifdef PM2X_R36S_PORT
    // Use a 44.1 kHz stereo PCM callback. Synthesis stays on
    // the producer thread; the SDL callback only copies buffered PCM.
    desired.callback = &SdlAudioService::outputCallback;
    desired.userdata = this;
#endif
    SDL_AudioSpec obtained{};
#ifdef PM2X_R36S_PORT
    const char* requestedOutput = std::getenv("PM2X_AUDIO_DEVICE");
    if (requestedOutput && !*requestedOutput) requestedOutput = nullptr;
    const char* requestedDriver = std::getenv("SDL_AUDIODRIVER");
    const std::string preferred = requestedDriver ? requestedDriver : "";
    std::vector<std::string> drivers{preferred};
    for (const char* fallback : {"alsa", "pulseaudio", "pipewire", "oss"}) {
        if (preferred != fallback) drivers.emplace_back(fallback);
    }
    for (const auto& driver : drivers) {
        // An empty preference lets SDL choose the firmware's default driver.
        SDL_setenv("SDL_AUDIODRIVER", driver.c_str(), 1);
        const char* label = driver.empty() ? "auto" : driver.c_str();
        if (SDL_InitSubSystem(SDL_INIT_AUDIO) != 0) {
            std::cerr << "R36S audio init (" << label << "): " << SDL_GetError() << '\n';
            continue;
        }
        const char* selectedDriver = SDL_GetCurrentAudioDriver();
        const std::string_view selected = selectedDriver ? selectedDriver : "";
        if (preferred.empty() && (selected == "dummy" || selected == "disk")) {
            std::cerr << "R36S audio: skipping non-speaker driver " << selected << '\n';
        } else {
            for (int i = 0; i < SDL_GetNumAudioDevices(0); ++i) {
                if (const char* name = SDL_GetAudioDeviceName(i, 0))
                    std::cerr << "R36S audio output " << i << ": " << name << '\n';
            }
            const char* output = requestedOutput && std::string_view(requestedOutput) == "default"
                ? nullptr : requestedOutput;
            device_ = SDL_OpenAudioDevice(output, 0, &desired, &obtained, 0);
            if (device_) {
                std::cerr << "R36S audio transport=callback driver=" << selected
                          << " output=" << (output ? output : "default")
                          << " rate=" << obtained.freq << " channels="
                          << static_cast<int>(obtained.channels)
                          << " period=" << obtained.samples << '\n';
                break;
            }
            std::cerr << "R36S audio open (" << selected << "): " << SDL_GetError() << '\n';
        }
        SDL_QuitSubSystem(SDL_INIT_AUDIO);
    }
#else
    device_ = SDL_OpenAudioDevice(nullptr, 0, &desired, &obtained, 0);
#endif
    if (device_ == 0U) {
#ifdef PM2X_R36S_PORT
        lastError_ = "no SDL speaker output could be opened";
#else
        lastError_ = SDL_GetError() ? SDL_GetError() : "SDL2 could not open an audio device";
#endif
        return false;
    }
    if (obtained.format != AUDIO_S16SYS || obtained.channels != 2U || obtained.freq <= 0) {
        lastError_ = "SDL2 returned an unsupported PCM format";
        SDL_CloseAudioDevice(device_);
        device_ = 0U;
        return false;
    }
    sampleRate_ = obtained.freq;
    channels_ = static_cast<int>(obtained.channels);
    // The SDL device consumes 1024-frame periods. Keep several periods of
    // reserve, independently of the video/VM loop. Bound latency to ~116 ms.
    chunkFrames_ = std::max<std::size_t>(256U, obtained.samples);
    const auto bytesPerFrame = static_cast<std::size_t>(channels_) * sizeof(std::int16_t);
    queuedTargetBytes_ = chunkFrames_ * 5U * bytesPerFrame;
    queuedLowBytes_ = chunkFrames_ * 4U * bytesPerFrame;
#ifdef PM2X_R36S_PORT
    // Reserve eight device periods for GS; other modes retain five.
    outputBuffer_.resize(chunkFrames_ * 8U * bytesPerFrame);
    callbackShortReads_ = 0;
    reportedShortReads_ = 0;
    clearOutputBuffer();
    callbackReceivedSignal_ = false;
    loggedCallbackSignal_ = false;
#endif
    primed_ = false;
    underruns_ = 0;
    renderedFrames_ = 0;
    stopProducer_ = false;
    try {
        producer_ = std::thread(&SdlAudioService::producerLoop, this);
    } catch (const std::exception& e) {
        lastError_ = std::string("audio producer startup failed: ") + e.what();
        SDL_CloseAudioDevice(device_);
        device_ = 0;
        return false;
    }
    SDL_PauseAudioDevice(device_, 0);
    lastError_.clear();
    return true;
}



void SdlAudioService::shutdown() {
    stopProducer_ = true;
    if (producer_.joinable()) producer_.join();
    std::lock_guard lock(mutex_);
    // Stop the active transport before destroying the synthesizers.
    if (device_ != 0U) SDL_PauseAudioDevice(device_, 1);
    stopMusic();
    fmEffect_.reset();
    fmEffects_.clear();
    if (device_ != 0U) {
        clearOutputBuffer();
        SDL_CloseAudioDevice(device_);
    }
    device_ = 0U;
    currentMusic_.clear();
    musicSampleFrames_ = 0U;
    fadeRemaining_ = 0U;
    midiStream_.reset();
    midiPlaying_ = false;
    initializedMidiMode_ = -1;
}

void SdlAudioService::setMuted(bool muted) {
    std::lock_guard lock(mutex_);
    if (muted_.exchange(muted) == muted) return;
    if (device_ != 0U) {
        // Discard already mixed output so the UI toggle takes effect at once.
        // The producer continues advancing MIDI while muted.
        clearOutputBuffer();
        primed_ = false;
    }
}

void SdlAudioService::setVolumePercent(int volume) {
    std::lock_guard lock(mutex_);
    const int bounded = std::clamp(volume, 0, 100);
    if (volumePercent_.exchange(bounded) == bounded) return;
    if (device_ != 0U) {
        // Discard queued samples so a menu adjustment has an immediate,
        // bounded response without restarting the independent producer.
        clearOutputBuffer();
        primed_ = false;
    }
}

void SdlAudioService::playMusic(const std::string& logicalName) {
    std::lock_guard lock(mutex_);
    if (!available()) return;
    stopMusic();
    if (isDriverInitializationResource(logicalName)) {
        lastError_ = "MIDI init resources must use the source INITMT/INITGM command: " +
                     logicalName;
        std::cerr << "Q26 audio: " << lastError_ << '\n';
        return;
    }
    if (logicalName.empty()) {
        lastError_ = "PC-98 music request has no mapped resource";
        return;
    }
    try {
        auto bytes = resources_.read(logicalName);
        if (musicMode_ == 0 || musicMode_ == 1) {
            if (initializedMidiMode_ != musicMode_ ||
                !midiStream_) {
                lastError_ = musicMode_ == 0
                    ? "MT-32 playback requires a successful INITMT.MMD command"
                    : "GM playback requires a successful INITGM.MMD command";
                std::cerr << "PC-98 MIDI: " << lastError_ << '\n';
                return;
            }
            std::string error;
            if (!midiStream_->startSong(bytes, error)) {
                lastError_ = error;
                std::cerr << "PC-98 MIDI: " << lastError_ << '\n';
                return;
            }
            midiPlaying_ = true;
            currentMusic_ = logicalName;
            musicSampleFrames_ = static_cast<std::size_t>(midiStream_->totalFrames());
            fadeRemaining_ = 0U;
            lastError_.clear();
#ifdef PM2X_R36S_PORT
            std::cerr << "R36S BGM backend=" << (musicMode_ == 0 ? "Munt/MT-32" : "FluidSynth/GS")
                      << " resource=" << logicalName << '\n';
#endif
            // Commit PCM only after the complete VM audio command batch.
            return;
        }
        fmMusic_.reset(pm2_fm98_open(bytes.data(), bytes.size(), sampleRate_, 0));
        if (!fmMusic_) throw std::runtime_error("98fmplayer could not load PMD song");
        currentMusic_ = logicalName;
        fadeRemaining_ = 0;
        lastError_.clear();
    } catch (const std::exception& exception) {
        lastError_ = "PC-98 resource read failed for " + logicalName + ": " + exception.what();
        std::cerr << "PC-98 audio: " << lastError_ << '\n';
    }
}

void SdlAudioService::setMusicMode(int mode) {
    std::lock_guard lock(mutex_);
    if (mode >= 0 && mode <= 2) {
        if (mode != musicMode_) {
            stopMusic();
            if (initializedMidiMode_ != mode) {
                midiStream_.reset();
                midiPlaying_ = false;
                initializedMidiMode_ = -1;
            }
        }
        musicMode_ = mode;
    }
}

void SdlAudioService::stopMusic() {
    std::lock_guard lock(mutex_);
    // A short already-mixed queue cannot separate old BGM from effect tails.
    // Leave it intact on ordinary STOP/PLAY; hard session reset clears it.
    finishMidi();
    fmMusic_.reset();
    currentMusic_.clear();
    musicSampleFrames_ = 0U;
    fadeRemaining_ = 0U;
}

void SdlAudioService::finishMidi() {
    if (!midiPlaying_) return;
    midiPlaying_ = false;
    std::string error;
    if (midiStream_ && !midiStream_->stopSong(error)) {
        midiStream_.reset();
        initializedMidiMode_ = -1;
        lastError_ = std::move(error);
        std::cerr << "PC-98 MIDI: " << lastError_ << '\n';
    }
    currentMusic_.clear();
    musicSampleFrames_ = 0U;
    fadeRemaining_ = 0U;
}

void SdlAudioService::fadeMusic() { fadeMusicForTicks(360U); }

void SdlAudioService::fadeMusicForTicks(unsigned ticks) {
    std::lock_guard lock(mutex_);
    if (!available() || currentMusic_.empty()) return;
    if (!ticks) { stopMusic(); return; }
    // MIDI attenuation follows musical ticks. FM uses a music-only host fade; effects are independent.
    if (!fmMusic_ && (!midiPlaying_ || !midiStream_)) return;
    const auto remaining = std::min(ticks, 360U);
    if (midiPlaying_ && midiStream_) midiStream_->beginFade(360U - remaining);
    fadeRemaining_ = static_cast<std::uint64_t>(sampleRate_) * remaining / 60U;
}

void SdlAudioService::playEffect(int number) {
    std::lock_guard lock(mutex_);
    if (!available() || number < 0) return;
    try {
        if (fmEffects_.empty()) fmEffects_ = resources_.read("PM2EFC.EFC");
        FmHandle next(pm2_fm98_effect(fmEffects_.data(), fmEffects_.size(), number, sampleRate_), pm2_fm98_close);
        if (!next) throw std::runtime_error("invalid FM effect table or index");
        fmEffect_ = std::move(next);
        if (!pm2_fm98_active(fmEffect_.get())) fmEffect_.reset();
        lastError_.clear();
    } catch (const std::exception& e) { lastError_ = e.what(); }
}

void SdlAudioService::setupSourceDriver(int mode) {
    std::lock_guard lock(mutex_);
    if (!available()) return;
    lastError_.clear();
    if (mode == 2) {
        if (musicMode_ == 2) stopMusic();
        fmEffect_.reset();
        try { fmEffects_ = resources_.read("PM2EFC.EFC"); }
        catch (const std::exception& e) { lastError_ = e.what(); }
    } else if (mode == 0 || mode == 1) {
        // M_SETUP_MMD starts the transport; INITMT/INITGM is a later command.
        finishMidi();
        midiStream_.reset();
        initializedMidiMode_ = -1;
    }
}

void SdlAudioService::resetSourceDriver(int mode) {
    std::lock_guard lock(mutex_);
    if (mode < 0 || mode > 2) {
        lastError_ = "PC-98 source driver reset received an invalid music mode";
        return;
    }
    // DMUSIC M_INIT stops both enabled music drivers; it does not perform
    // M_SETUP_OFF or reload the MIDI sound unit's INIT data.
    setMusicMode(mode);
    stopMusic();
    fmEffect_.reset();
    lastError_.clear();
}

void SdlAudioService::resetSession(int mode) {
    std::lock_guard lock(mutex_);
    if (mode < 0 || mode > 2) { resetSourceDriver(mode); return; }
    resetSourceDriver(mode);
    if (device_ != 0U) clearOutputBuffer();
    primed_ = false;
    midiStream_.reset();
    midiPlaying_ = false;
    initializedMidiMode_ = -1;
    musicMode_ = mode;
    // Host session/restore boundary: discard old MIDI and PCM state.
    lastError_.clear();
}

void SdlAudioService::initializeSourceMidi(int mode,
                                          const std::string& logicalName) {
    std::lock_guard lock(mutex_);
    auto basename = logicalName.substr(logicalName.find_last_of("/\\") == std::string::npos
        ? 0U : logicalName.find_last_of("/\\") + 1U);
    std::transform(basename.begin(), basename.end(), basename.begin(), [](unsigned char c) {
        return static_cast<char>(std::toupper(c));
    });
    const bool matching = (mode == 0 && (basename == "INITMT" || basename == "INITMT.MMD")) ||
                          (mode == 1 && (basename == "INITGM" || basename == "INITGM.MMD"));
    if (!matching || mode != musicMode_) {
        lastError_ = "invalid PC-98 MIDI init request: " + logicalName;
        return;
    }
    stopMusic();
    midiStream_.reset();
    midiPlaying_ = false;
    initializedMidiMode_ = -1;
    try {
        const auto payload = resources_.read(logicalName);
        std::string parseError;
        const auto initSong = parseMmdSong(payload, &parseError);
        if (!initSong || initSong->activeTracks == 0U ||
            initSong->events.empty() || initSong->loops()) {
            lastError_ = "PC-98 MIDI init resource is invalid: " + logicalName +
                         (parseError.empty() ? std::string{} : ": " + parseError);
            return;
        }
        std::string backendError;
        if (!available()) { lastError_ = "SDL output is unavailable"; return; }
        if (mode == 0) {
            midiStream_ = createMt32MmdDevice(payload, sampleRate_, backendError);
        } else {
            const char* sf2 = std::getenv("PM2X_GM_SF2");
            if (sf2 == nullptr || *sf2 == '\0') {
                backendError = "GM requires PM2X_GM_SF2 (user-supplied SoundFont)";
            } else {
                midiStream_ = createGmMmdDevice(payload, sf2, sampleRate_, backendError);
            }
        }
        if (!midiStream_) {
            lastError_ = backendError.empty()
                ? "PC-98 MIDI synth or retail init resource is unavailable"
                : std::move(backendError);
            return;
        }
        initializedMidiMode_ = mode;
        lastError_.clear();
    } catch (const std::exception& exception) {
        lastError_ = "PC-98 MIDI init resource read failed for " + logicalName +
                     ": " + exception.what();
    }
}

SourceAudioCapabilities SdlAudioService::sourceAudioCapabilities() const {
    std::lock_guard lock(mutex_);
    const auto outputReady = available();
    SourceAudioBackendProbe fm{outputReady, true, false, false, {}};
    try {
        auto effect = resources_.read("PM2EFC.EFC");
        FmHandle probe(pm2_fm98_effect(effect.data(), effect.size(), 0, sampleRate_), pm2_fm98_close);
        fm.initResourceReady = bool(probe);
        auto song = resources_.read("P1.M");
        probe.reset(pm2_fm98_open(song.data(), song.size(), sampleRate_, 0));
        fm.sourceSequenceReady = bool(probe);
        if (!fm.initResourceReady || !fm.sourceSequenceReady) fm.diagnostic = "98fmplayer could not load FM resources";
    } catch (const std::exception& e) { fm.diagnostic = e.what(); }

    std::vector<std::uint8_t> mt32Init;
    std::vector<std::uint8_t> gmInit;
    std::string mt32InitError;
    std::string gmInitError;
    try {
        mt32Init = resources_.read("INITMT.MMD");
    } catch (const std::exception& exception) {
        mt32InitError = std::string("INITMT.MMD resource is unavailable: ") +
                        exception.what();
    }
    try {
        gmInit = resources_.read("INITGM.MMD");
    } catch (const std::exception& exception) {
        gmInitError = std::string("INITGM.MMD resource is unavailable: ") +
                      exception.what();
    }

    bool mt32SequenceReady = false;
    bool gmSequenceReady = false;
    std::string mt32SequenceError;
    std::string gmSequenceError;
    try {
        const auto bytes = resources_.read("P1.MMD");
        const auto song = parseMmdSong(bytes, &mt32SequenceError);
        mt32SequenceReady = song && !song->events.empty();
    } catch (const std::exception& exception) {
        mt32SequenceError = std::string("P1.MMD source sequence is unavailable: ") +
                            exception.what();
    }
    try {
        const auto bytes = resources_.read("G1.MMD");
        const auto song = parseMmdSong(bytes, &gmSequenceError);
        gmSequenceReady = song && !song->events.empty();
    } catch (const std::exception& exception) {
        gmSequenceError = std::string("G1.MMD source sequence is unavailable: ") +
                          exception.what();
    }

    std::string mt32Error;
    const bool mt32SynthReady = outputReady && !mt32Init.empty() &&
        mt32MmdBackendReady(mt32Init, sampleRate_, mt32Error);
    const char* sf2 = std::getenv("PM2X_GM_SF2");
    std::string gmError;
    const bool gmSynthReady = outputReady && sf2 != nullptr &&
        *sf2 != '\0' && !gmInit.empty() &&
        gmMmdBackendReady(sf2, gmInit, sampleRate_, gmError);

    std::string mt32Diagnostic;
    if (!outputReady) {
        mt32Diagnostic = "SDL output is unavailable";
    } else if (!mt32InitError.empty()) {
        mt32Diagnostic = mt32InitError;
    } else if (!mt32SynthReady) {
        mt32Diagnostic = mt32Error.empty()
            ? "MT-32 requires libmt32emu and valid user-owned ROMs"
            : mt32Error;
    } else if (!mt32SequenceReady) {
        mt32Diagnostic = mt32SequenceError.empty()
            ? "P1.MMD could not be decoded by the source MMD parser"
            : mt32SequenceError;
    }
    std::string gmDiagnostic;
    if (!outputReady) {
        gmDiagnostic = "SDL output is unavailable";
    } else if (!gmInitError.empty()) {
        gmDiagnostic = gmInitError;
    } else if (sf2 == nullptr || *sf2 == '\0') {
        gmDiagnostic = "GM requires PM2X_GM_SF2 (user-supplied SoundFont)";
    } else if (!gmSynthReady) {
        gmDiagnostic = gmError.empty()
            ? "FluidSynth could not load the SoundFont or process INITGM SysEx"
            : gmError;
    } else if (!gmSequenceReady) {
        gmDiagnostic = gmSequenceError.empty()
            ? "G1.MMD could not be decoded by the source MMD parser"
            : gmSequenceError;
    }
    const SourceAudioBackendProbe mt32{
        outputReady, mt32SynthReady, !mt32Init.empty(), mt32SequenceReady,
        std::move(mt32Diagnostic)};
    const SourceAudioBackendProbe gm{
        outputReady, gmSynthReady, !gmInit.empty(), gmSequenceReady,
        std::move(gmDiagnostic)};
    return detectSourceAudioCapabilities(fm, mt32, gm);
}

bool SdlAudioService::active() const {
    return !currentMusic_.empty() || bool(fmEffect_);
}

std::size_t SdlAudioService::bufferedBytes() {
#ifdef PM2X_R36S_PORT
    std::lock_guard lock(outputMutex_);
    return outputSize_;
#else
    return SDL_GetQueuedAudioSize(device_);
#endif
}

void SdlAudioService::clearOutputBuffer() {
#ifdef PM2X_R36S_PORT
    std::lock_guard lock(outputMutex_);
    callbackExpectPcm_.store(false, std::memory_order_relaxed);
    outputRead_ = 0;
    outputSize_ = 0;
#else
    SDL_ClearQueuedAudio(device_);
#endif
}

#ifdef PM2X_R36S_PORT
bool SdlAudioService::writeOutput(const void* samples, std::size_t size) {
    std::lock_guard lock(outputMutex_);
    const auto capacity = outputBuffer_.size();
    if (size > capacity - outputSize_) return false;
    const auto write = (outputRead_ + outputSize_) % capacity;
    const auto first = std::min(size, capacity - write);
    const auto* bytes = static_cast<const Uint8*>(samples);
    std::memcpy(outputBuffer_.data() + write, bytes, first);
    std::memcpy(outputBuffer_.data(), bytes + first, size - first);
    outputSize_ += size;
    return true;
}

void SdlAudioService::outputCallback(void* userdata, Uint8* stream, int length) {
    if (length <= 0) return;
    auto& audio = *static_cast<SdlAudioService*>(userdata);
    const auto requested = static_cast<std::size_t>(length);
    std::size_t copied = 0;
    {
        std::lock_guard lock(audio.outputMutex_);
        copied = std::min(requested, audio.outputSize_);
        if (copied != 0) {
            const auto capacity = audio.outputBuffer_.size();
            const auto first = std::min(copied, capacity - audio.outputRead_);
            std::memcpy(stream, audio.outputBuffer_.data() + audio.outputRead_, first);
            std::memcpy(stream + first, audio.outputBuffer_.data(), copied - first);
            audio.outputRead_ = (audio.outputRead_ + copied) % capacity;
            audio.outputSize_ -= copied;
        }
    }
    if (copied < requested && audio.callbackExpectPcm_.load(std::memory_order_relaxed))
        audio.callbackShortReads_.fetch_add(1, std::memory_order_relaxed);
    std::memset(stream + copied, 0, requested - copied);
    if (!audio.callbackReceivedSignal_.load(std::memory_order_relaxed) &&
        std::any_of(stream, stream + copied, [](Uint8 byte) { return byte != 0; }))
        audio.callbackReceivedSignal_.store(true, std::memory_order_relaxed);
}
#endif

void SdlAudioService::producerLoop() {
    using namespace std::chrono_literals;
    while (!stopProducer_) {
        {
            std::lock_guard lock(mutex_);
#ifdef PM2X_R36S_PORT
            if (!loggedCallbackSignal_ && callbackReceivedSignal_) {
                loggedCallbackSignal_ = true;
                std::cerr << "R36S audio callback: delivered nonzero PCM\n";
            }
#endif
            try {
                if (active()) {
                    const auto queued = bufferedBytes();
                    if (primed_ && queued == 0U) ++underruns_;
#ifdef PM2X_R36S_PORT
                    // Extra reserve only for GS. Preserve FM/MT-32 latency.
                    const auto periodBytes = chunkFrames_ * static_cast<std::size_t>(channels_) * sizeof(std::int16_t);
                    const auto low = musicMode_ == 1 ? periodBytes * 7U : queuedLowBytes_;
                    const auto target = musicMode_ == 1 ? periodBytes * 8U : queuedTargetBytes_;
                    if (queued < low) fillQueue(target);
#else
                    if (queued < queuedLowBytes_) fillQueue(queuedTargetBytes_);
#endif
                    primed_ = active() && bufferedBytes() != 0U;
                } else {
                    primed_ = false;
                }
#ifdef PM2X_R36S_PORT
                callbackExpectPcm_.store(primed_ && active(), std::memory_order_relaxed);
                const auto shortReads = callbackShortReads_.load(std::memory_order_relaxed);
                if (shortReads != reportedShortReads_ && (reportedShortReads_ == 0U || shortReads - reportedShortReads_ >= 10U)) {
                    reportedShortReads_ = shortReads;
                    std::cerr << "R36S audio callback short reads=" << shortReads
                              << " mode=" << musicMode_ << " resource=" << currentMusic_ << '\n';
                }
#endif
            } catch (const std::exception& ex) {
#ifdef PM2X_R36S_PORT
                callbackExpectPcm_.store(false, std::memory_order_relaxed);
#endif
                stopMusic();
                lastError_ = std::string("PCM producer: ") + ex.what();
                primed_ = false;
            }
        }
        std::this_thread::sleep_for(3ms);
    }
}

void SdlAudioService::update() {
    // Audio is produced even during a long VM/render stall. No synthesis on
    // the main loop. Keep this method for the AudioService contract.
}

void SdlAudioService::fillQueue(std::size_t minimumBytes) {
    if (!available()) return;
    const auto bytesPerFrame = static_cast<std::size_t>(channels_) * sizeof(std::int16_t);
    const auto periodBytes = chunkFrames_ * bytesPerFrame;
    const auto periods = (minimumBytes + periodBytes - 1U) / periodBytes;
    // The device can consume a period while it is being synthesized. Bound
    // each pass so that slow rendering cannot monopolize the command lock.
    for (std::size_t period = 0; period < periods && !stopProducer_; ++period) {
        const auto queued = bufferedBytes();
        if (queued >= minimumBytes) break;
        const auto bytesNeeded = minimumBytes - queued;
        const auto frames = std::max<std::size_t>(
            1U, std::min(chunkFrames_, (bytesNeeded + bytesPerFrame - 1U) / bytesPerFrame));
#ifdef PM2X_R36S_PORT
        const auto renderStart = std::chrono::steady_clock::now();
#endif
        auto pcm = renderFrames(frames);
#ifdef PM2X_R36S_PORT
        if (musicMode_ == 1 && frames >= chunkFrames_ / 2) {
            const auto now = std::chrono::steady_clock::now();
            const auto micros = std::chrono::duration_cast<std::chrono::microseconds>(now-renderStart).count();
            if (micros > static_cast<long long>(frames)*1000000/sampleRate_ && now-lastSlowRenderLog_ > std::chrono::seconds(1)) {
                lastSlowRenderLog_ = now;
                std::cerr << "R36S GS slow render us=" << micros << " frames=" << frames
                          << " queued_bytes=" << queued << " resource=" << currentMusic_ << '\n';
            }
        }
#endif
        if (pcm.empty()) break;
        const auto bytes = static_cast<Uint32>(pcm.size() * sizeof(std::int16_t));
#ifdef PM2X_R36S_PORT
        if (!writeOutput(pcm.data(), bytes)) {
            lastError_ = "PCM ring buffer full";

            if (!loggedQueueFailure_) {
                std::cerr << "R36S audio queue: " << lastError_ << '\n';
                loggedQueueFailure_ = true;
            }
#else
        if (SDL_QueueAudio(device_, pcm.data(), bytes) != 0) {
            lastError_ = SDL_GetError();
#endif
            break;
        }
        renderedFrames_ += frames;
#ifdef PM2X_R36S_PORT
        if (!loggedSignal_ &&
            std::any_of(pcm.begin(), pcm.end(), [](auto sample) { return sample != 0; })) {
            loggedSignal_ = true;
            std::cerr << "R36S audio: buffered nonzero game PCM for callback\n";
        }
#endif
        if (!active()) break;
    }
}

std::vector<std::int16_t> SdlAudioService::renderFrames(std::size_t frameCount) {
    std::vector<std::int16_t> pcm(frameCount * static_cast<std::size_t>(channels_), 0);
    const auto applyOutputVolume = [this](std::vector<std::int16_t>& samples) {
        if (muted_.load()) {
            std::fill(samples.begin(), samples.end(), 0);
            return;
        }
        const int volume = volumePercent_.load();
#ifdef PM2X_R36S_PORT
        const int gain = r36sOutputGainPercent(volume);
        for (auto& sample : samples) sample = r36sOutputSample(sample, gain);
#else
        if (volume < 100) {
            for (auto& sample : samples)
                sample = static_cast<std::int16_t>(static_cast<int>(sample) * volume / 100);
        }
#endif
    };
    if (fmMusic_) {
        pm2_fm98_mask_fm6(fmMusic_.get(), pm2_fm98_effect_busy(fmEffect_.get()));
        pm2_fm98_render(fmMusic_.get(), pcm.data(), frameCount);
        if (fadeRemaining_) {
            for (std::size_t i=0; i<frameCount; ++i) {
                const auto scale = std::min(1.0, double(fadeRemaining_) / (sampleRate_ * 6.0));
                for (int c=0;c<2;++c) pcm[2*i+c] = static_cast<std::int16_t>(pcm[2*i+c]*scale);
                if (fadeRemaining_) --fadeRemaining_;
            }
            if (!fadeRemaining_) stopMusic();
        }
        if (fmMusic_ && !pm2_fm98_active(fmMusic_.get())) stopMusic();
    }
    if (fmEffect_) {
        std::vector<std::int16_t> fx(frameCount*2U);
        pm2_fm98_render(fmEffect_.get(),fx.data(),frameCount);
        for (std::size_t i=0; i<pcm.size();++i)
            pcm[i]=static_cast<std::int16_t>(std::clamp(int(pcm[i])+int(fx[i]),-32768,32767));
        if (!pm2_fm98_active(fmEffect_.get())) fmEffect_.reset();
    }
    if (!midiPlaying_ || !midiStream_) {
        applyOutputVolume(pcm);
        return pcm;
    }
    const auto request = fadeRemaining_ == 0U ? frameCount :
        static_cast<std::size_t>(std::min<std::uint64_t>(frameCount, fadeRemaining_));
    std::vector<std::int16_t> midi(request * 2U, 0);
    std::size_t produced = 0U;
    std::string error;
    const bool ok = midiStream_->render(midi, produced, error);
    const bool fading = fadeRemaining_ > 0U;
    for (std::size_t frame = 0; frame < produced; ++frame) {
        if (fading) --fadeRemaining_;
        for (std::size_t channel = 0; channel < 2U; ++channel) {
            const auto i = frame * 2U + channel;
            // Reserve headroom when two independently synthesized buses overlap.
            const auto mixed = static_cast<int>(pcm[i]) +
                               static_cast<int>(midi[i]) / 2;
            // Smooth peak compression above 75% rather than a hard flat top.
            const int magnitude = std::abs(mixed);
            const int excess = std::max(0, magnitude - 24576);
            const int limited = excess == 0 ? magnitude :
                24576 + static_cast<int>(8191LL * excess / (8191 + excess));
            pcm[i] = static_cast<std::int16_t>(mixed < 0 ? -limited : limited);
        }
    }
    if (!ok) {
        lastError_ = error;
        std::cerr << "PC-98 MIDI: " << lastError_ << '\n';
    }
    if (!ok) {
        // Failed transport cannot safely preserve synth state.
        midiStream_.reset();
        initializedMidiMode_ = -1;
    }
    if (!ok || produced < request || (fading && fadeRemaining_ == 0U)) finishMidi();
    applyOutputVolume(pcm);
    return pcm;
}

} // namespace pm2
