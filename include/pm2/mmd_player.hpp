#pragma once

#include <array>
#include <bitset>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <functional>
#include <span>
#include <string>
#include <vector>

namespace pm2 {

enum class MmdEventKind : std::uint8_t {
    Midi,
    SysEx,
    Tempo,
    ChannelChange, // internal E6 channel state; never sent to synth
};

struct MmdEvent {
    std::uint64_t tick{};
    std::uint32_t order{};
    std::uint8_t track{};
    MmdEventKind kind{MmdEventKind::Midi};
    // Complete short MIDI message in status/data1/data2 form. Program and
    // channel pressure use only data1.
    std::uint8_t status{};
    std::uint8_t data1{};
    std::uint8_t data2{};
    // MMD E7: tempo multiplier where 0x40 is 100%, and interpolation speed.
    std::uint8_t tempoMultiplier{};
    std::uint8_t tempoInterpolation{};
    // Complete SysEx message, including F0 and F7.
    std::vector<std::uint8_t> sysex;
    // Ordinary slot expiration follows all commands on this track/tick.
    bool releaseAfterCommands{};
};

struct MmdSong {
    int tempoBpm{};
    std::uint64_t lengthTicks{};
    // For infinite MMD loops, this is the start of the repeating event
    // interval after one warm-up cycle. The interval is half-open.
    std::uint64_t loopStartTick{};
    std::uint64_t loopEndTick{};
    std::size_t activeTracks{};
    std::vector<MmdEvent> events;

    struct FadeTrack { std::uint8_t channel{0xffU}; std::uint64_t endTick{}; bool looping{}; };
    std::array<FadeTrack, 18> fadeTracks{};

    bool loops() const noexcept { return loopEndTick > loopStartTick; }
};

struct MmdRenderTimeline {
    std::vector<std::uint64_t> eventFrames;
    std::uint64_t totalFrames{};
    std::uint64_t loopStartFrame{};
    std::uint64_t loopEndFrame{};
    // Compact musical tick boundaries, not PCM; used for driver CC7 fade.
    std::vector<std::uint32_t> tickFrames;
};

std::optional<MmdSong> parseMmdSong(std::span<const std::uint8_t> bytes,
                                    std::string* error = nullptr);

std::optional<MmdRenderTimeline> buildMmdRenderTimeline(
    const MmdSong& song, int sampleRate, std::uint32_t maxDurationSeconds,
    std::string* error = nullptr);

// State belongs to the audio service (one owner, no audio callback thread).
// The event cursor rewinds at loopEndFrame without resetting the synth, so
// notes, release tails and controller state survive a repeat.
class MmdPlaybackCursor {
public:
    using Dispatch = std::function<bool(const MmdEvent&, std::string&)>;
    using Write = std::function<bool(std::span<std::int16_t>, std::string&)>;
    MmdPlaybackCursor(MmdSong song, MmdRenderTimeline timeline, unsigned phase = 0U);
    void beginFade(unsigned elapsedHostTicks = 0U);
    unsigned tickPhase() const noexcept { return tickPhase_; }
    std::uint64_t totalFrames() const noexcept { return timeline_.totalFrames; }
    bool render(std::span<std::int16_t> stereo, std::size_t& produced,
                const Dispatch& dispatch, const Write& write, std::string& error);
    // Stop only notes actually dispatched by this cursor. No device reset.
    bool releaseNotes(const Dispatch& dispatch, std::string& error);
    // MPU mstart resets these controllers, not the synth or patch memory.
    static bool resetChannelControllers(const Dispatch& dispatch, std::string& error);
private:
    MmdSong song_;
    MmdRenderTimeline timeline_;
    std::uint64_t frame_{};
    std::size_t eventIndex_{};
    std::size_t loopEventIndex_{};
    std::array<std::bitset<128>, 16> activeNotes_{};
    std::array<std::uint8_t, 18> rawVolume_{};
    std::array<std::uint8_t, 18> trackChannel_{};
    std::size_t tickIndex_{};
    unsigned tickPhase_{};
    unsigned fadeAttenuation_{};
    bool fading_{};
    bool fadeRefresh_{};
    bool fadeFinished_{};
    bool emitFadeVolumes(std::uint64_t tick, const Dispatch& dispatch, std::string& error);
};

class MmdPcmStream {
public:
    virtual ~MmdPcmStream() = default;
    // INIT owns the synthesizer; PLAY only replaces its sequence cursor.
    virtual bool startSong(std::span<const std::uint8_t> mmd, std::string& error) = 0;
    virtual bool stopSong(std::string& error) = 0;
    virtual void beginFade(unsigned elapsedHostTicks) = 0;
    virtual std::uint64_t totalFrames() const noexcept = 0;
    // produced counts stereo frames. A short successful read is finite EOF.
    virtual bool render(std::span<std::int16_t> stereo, std::size_t& produced,
                        std::string& error) = 0;
};

} // namespace pm2
