#pragma once

#include "pm2/audio.hpp"
#include "pm2/fm98.h"
#include "pm2/resource_provider.hpp"
#include "pm2/sdl2_compat.hpp"

#include <cstddef>
#include <cstdint>
#include <atomic>
#include <chrono>
#include <string>
#include <memory>
#include <vector>
#include <mutex>
#include <thread>
#include <atomic>
#include <chrono>

namespace pm2 {

class MmdPcmStream;

// SDL queue-audio backend for original PC-98 music resources.
class SdlAudioService final : public AudioService {
public:
    explicit SdlAudioService(const ResourceProvider& resources);
    SdlAudioService(const SdlAudioService&) = delete;
    SdlAudioService& operator=(const SdlAudioService&) = delete;
    ~SdlAudioService() override;

    bool initialize();
    void shutdown();
    void update() override;
    void setMuted(bool muted);
    bool muted() const noexcept { return muted_.load(); }
    void setVolumePercent(int volume);
    int volumePercent() const noexcept { return volumePercent_.load(); }

    bool available() const { std::lock_guard lock(mutex_); return device_ != 0U; }
    std::string currentMusic() const { std::lock_guard lock(mutex_); return currentMusic_; }
    std::string lastError() const { std::lock_guard lock(mutex_); return lastError_; }
    // Keep a VM command batch atomic with respect to the independent producer.
    auto lockCommandBatch() { return std::unique_lock<std::recursive_mutex>(mutex_); }
    std::uint64_t renderedFrames() const { std::lock_guard lock(mutex_); return renderedFrames_; }
    std::uint64_t underruns() const { std::lock_guard lock(mutex_); return underruns_; }
    // MIDI timeline length (initial pass), not a resident PCM buffer size.
    std::size_t musicSampleFrames() const { std::lock_guard lock(mutex_); return musicSampleFrames_; }

    void playMusic(const std::string& logicalName) override;
    void setMusicMode(int mode) override;
    void stopMusic() override;
    void fadeMusic() override;
    void fadeMusicForTicks(unsigned ticks) override;
    void playEffect(int number) override;
    void setupSourceDriver(int mode) override;
    void resetSourceDriver(int mode) override;
    void resetSession(int mode) override;
    void initializeSourceMidi(int mode, const std::string& logicalName) override;
    SourceAudioCapabilities sourceAudioCapabilities() const override;

private:
    void producerLoop();
    bool active() const;
    void fillQueue(std::size_t minimumBytes);
    void finishMidi();
    std::size_t bufferedBytes();
    void clearOutputBuffer();
#ifdef PM2X_R36S_PORT
    static void outputCallback(void* userdata, Uint8* stream, int length);
    bool writeOutput(const void* samples, std::size_t size);
    std::mutex outputMutex_;
    std::vector<Uint8> outputBuffer_;
    std::size_t outputRead_{};
    std::size_t outputSize_{};
    std::atomic<bool> callbackReceivedSignal_{false};
    std::atomic<bool> callbackExpectPcm_{false};
    std::atomic<unsigned> callbackShortReads_{0};
    unsigned reportedShortReads_{};
    bool loggedCallbackSignal_{};
    std::chrono::steady_clock::time_point lastSlowRenderLog_{};
#endif

    std::vector<std::int16_t> renderFrames(std::size_t frameCount);

    mutable std::recursive_mutex mutex_;
    std::thread producer_;
    std::atomic<bool> stopProducer_{false};
    std::atomic<bool> muted_{false};
    std::atomic<int> volumePercent_{100};
#ifdef PM2X_R36S_PORT
    bool loggedSignal_{};
    bool loggedQueueFailure_{};
#endif
    bool primed_{};
    std::uint64_t underruns_{};
    std::uint64_t renderedFrames_{};
    std::size_t queuedLowBytes_{};
    const ResourceProvider& resources_;
    int musicMode_{2};
    SDL_AudioDeviceID device_{};
    int sampleRate_{44100};
    int channels_{2};
    std::size_t chunkFrames_{4096U};
    std::size_t queuedTargetBytes_{44100U * 2U * 2U};
    std::unique_ptr<MmdPcmStream> midiStream_;
    bool midiPlaying_{};
    using FmHandle = std::unique_ptr<pm2_fm98, decltype(&pm2_fm98_close)>;
    FmHandle fmMusic_{nullptr, pm2_fm98_close};
    FmHandle fmEffect_{nullptr, pm2_fm98_close};
    std::vector<std::uint8_t> fmEffects_;
    int initializedMidiMode_{-1};
    std::string currentMusic_;
    std::string lastError_;
    std::size_t musicSampleFrames_{};
    std::uint64_t fadeRemaining_{};
};

} // namespace pm2
