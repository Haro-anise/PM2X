#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace pm2 {

enum class RetailAudioCommandKind : std::int32_t {
    None = 0,
    PlayNumber = 1,
    PlayNamed = 2,
    Stop = 3,
    Fade = 4,
    Effect = 5,
    SetMode = 6,
    ResetSourceDriver = 7,
    InitializeSourceMidi = 8,
};

// Readiness for a source engine is stricter than an open PCM device or a
// note-preview renderer. All four checks must pass before START is told that
// the engine is available: output, synth, original init resource, and the
// retail MMD command stream.
struct SourceAudioBackendProbe {
    bool outputReady{};
    bool synthesizerReady{};
    bool initResourceReady{};
    bool sourceSequenceReady{};
    std::string diagnostic;
};

struct SourceAudioCapabilities {
    bool fmReady{};
    bool mt32Ready{};
    bool gmReady{};
    std::string fmDiagnostic{"FM/PMD + OPNA backend is unavailable"};
    std::string mt32Diagnostic{
        "MT-32 source MMD controller and SysEx path is unavailable"};
    std::string gmDiagnostic{
        "GM source MMD controller and SysEx path is unavailable"};

    bool midiReady() const noexcept { return mt32Ready || gmReady; }
    bool supportsMusicMode(int mode) const noexcept;
    std::string unavailableReason(int mode) const;
};

SourceAudioCapabilities detectSourceAudioCapabilities(
    const SourceAudioBackendProbe& fm,
    const SourceAudioBackendProbe& mt32,
    const SourceAudioBackendProbe& gm);

struct RetailAudioState {
    std::uint64_t serial{};
    RetailAudioCommandKind command{RetailAudioCommandKind::None};
    int lastMusicOperation{-1};
    int argument{};
    // Persisted in legacy musicMode: 0=MT-32, 1=GM, 2=FM/PMD.
    // 0/1 remain backward compatible with v12 checkpoints.
    int musicMode{2};
    int currentNumber{-1};
    int lastEffect{-1};
    bool playing{};
    bool fading{};
    // Restore-only metadata from the saved VM FOUT_TIMER; no wire change.
    unsigned fadeTicksRemaining{360U};
    // Host restore metadata; serialized via PM2_AUDIO_MIDI_INIT_MODE_PLUS_ONE.
    bool midiInitialized{};
    std::string currentResource;
    std::string sourceScript;
    std::size_t sourceLine{};
};

std::string numberedMusicResource(int number, int musicMode);

// Host capability projection of START.TXT WIDONGEN's two type selectors.
// An empty mapping means the original selector is left untouched.
struct StartupAudioMenu {
    std::string packed;
    std::vector<int> sourceIndices;
};
StartupAudioMenu startupAudioMenu(std::string_view packed,
                                  const SourceAudioCapabilities& capabilities);

class AudioService {
public:
    virtual ~AudioService() = default;
    virtual void playMusic(const std::string& logicalName) = 0;
    virtual void setMusicMode(int mode) = 0;
    virtual void stopMusic() = 0;
    virtual void fadeMusic() = 0;
    virtual void fadeMusicForTicks(unsigned ticks) { if (ticks) fadeMusic(); else stopMusic(); }
    virtual void playEffect(int number) = 0;
    virtual void update() = 0;
    virtual void setupSourceDriver(int) {}
    virtual void resetSourceDriver(int) {}
    // Host lifecycle boundary, distinct from source M_INIT (MUSIC(5)).
    virtual void resetSession(int mode) { resetSourceDriver(mode); }
    virtual void initializeSourceMidi(int, const std::string&) {}
    virtual SourceAudioCapabilities sourceAudioCapabilities() const { return {}; }
};

class NullAudioService final : public AudioService {
public:
    void playMusic(const std::string&) override {}
    void setMusicMode(int) override {}
    void stopMusic() override {}
    void fadeMusic() override {}
    void playEffect(int) override {}
    void update() override {}
};

class AudioCommandConsumer {
public:
    void reset() noexcept { lastSerial_ = 0; }
    bool consume(const RetailAudioState& state, AudioService& service);
    void reconcile(const RetailAudioState& state, AudioService& service);
    std::uint64_t lastSerial() const noexcept { return lastSerial_; }
private:
    std::uint64_t lastSerial_{};
};

} // namespace pm2
