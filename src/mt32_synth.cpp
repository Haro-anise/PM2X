#include "pm2/mt32_synth.hpp"

#include "pm2/mmd_player.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <initializer_list>
#include <limits>
#include <memory>
#include <string>
#include <vector>
#include <utility>

#ifdef PM2X_HAS_MT32EMU
#include <mt32emu/mt32emu.h>
#include <mt32emu/FileStream.h>
#include <mt32emu/ROMInfo.h>
#include <mt32emu/Synth.h>
#include <mt32emu/SampleRateConverter.h>
#endif

namespace pm2 {
#ifdef PM2X_HAS_MT32EMU
namespace {

namespace fs = std::filesystem;

using ImagePtr =
    std::unique_ptr<const MT32Emu::ROMImage,
                    void (*)(const MT32Emu::ROMImage*)>;

struct RomPair {
    MT32Emu::FileStream controlFile;
    MT32Emu::FileStream pcmFile;
    ImagePtr controlImage{nullptr, MT32Emu::ROMImage::freeROMImage};
    ImagePtr pcmImage{nullptr, MT32Emu::ROMImage::freeROMImage};
};

fs::path locateRom(const char* specificEnv,
                   std::initializer_list<const char*> names) {
    const char* direct = std::getenv(specificEnv);
    if (direct != nullptr && *direct != '\0') {
        return fs::path(direct);
    }
    const char* directory = std::getenv("PM2X_MT32_ROM_DIR");
    if (directory == nullptr || *directory == '\0') {
        return {};
    }
    for (const char* name : names) {
        const auto path = fs::path(directory) / name;
        if (fs::is_regular_file(path)) {
            return path;
        }
    }
    return fs::path(directory) / *names.begin();
}

bool openRomPair(RomPair& pair, std::string& error) {
    const auto control = locateRom(
        "PM2X_MT32_CONTROL_ROM",
        {"CM32L_CONTROL.ROM", "MT32_CONTROL.ROM",
         "CM32L_CONTROL.rom", "MT32_CONTROL.rom"});
    const auto pcm = locateRom(
        "PM2X_MT32_PCM_ROM",
        {"CM32L_PCM.ROM", "MT32_PCM.ROM", "CM32L_PCM.rom", "MT32_PCM.rom"});
    if (control.empty() || pcm.empty()) {
        error = "MT-32 requires user-owned Control and PCM ROMs via "
                "PM2X_MT32_ROM_DIR or PM2X_MT32_CONTROL_ROM and "
                "PM2X_MT32_PCM_ROM";
        return false;
    }
    if (!pair.controlFile.open(control.string().c_str()) ||
        !pair.pcmFile.open(pcm.string().c_str())) {
        error = "MT-32 Control/PCM ROM paths could not be opened";
        return false;
    }
    pair.controlImage.reset(
        MT32Emu::ROMImage::makeROMImage(&pair.controlFile));
    pair.pcmImage.reset(MT32Emu::ROMImage::makeROMImage(&pair.pcmFile));
    if (!pair.controlImage || !pair.pcmImage ||
        !pair.controlImage->getROMInfo() || !pair.pcmImage->getROMInfo() ||
        pair.controlImage->getROMInfo()->type != MT32Emu::ROMInfo::Control ||
        pair.pcmImage->getROMInfo()->type != MT32Emu::ROMInfo::PCM ||
        pair.controlImage->getROMInfo()->pairType != MT32Emu::ROMInfo::Full ||
        pair.pcmImage->getROMInfo()->pairType != MT32Emu::ROMInfo::Full) {
        error = "MT-32 Control/PCM ROM checksum or type is not recognized by "
                "libmt32emu";
        return false;
    }
    return true;
}

bool dispatchEvent(MT32Emu::Synth& synth, const MmdEvent& event,
                   std::string& error) {
    if (event.kind == MmdEventKind::Tempo || event.kind == MmdEventKind::ChannelChange) {
        return true;
    }
    if (event.kind == MmdEventKind::SysEx) {
        if (event.sysex.size() > std::numeric_limits<std::uint32_t>::max() ||
            !synth.playSysex(event.sysex.data(),
                             static_cast<std::uint32_t>(event.sysex.size()))) {
            error = "MT-32 rejected an MMD SysEx event";
            return false;
        }
        return true;
    }
    const auto packed = static_cast<std::uint32_t>(event.status) |
                        (static_cast<std::uint32_t>(event.data1) << 8U) |
                        (static_cast<std::uint32_t>(event.data2) << 16U);
    if (!synth.playMsg(packed)) {
        error = "MT-32 MIDI event queue rejected an MMD event";
        return false;
    }
    return true;
}

bool renderRange(MT32Emu::Synth& synth,
                 MT32Emu::SampleRateConverter& resampler,
                 const MmdSong& song, const MmdRenderTimeline& timeline,
                 std::uint64_t frameCount, std::vector<std::int16_t>* output,
                 std::string& error) {
    std::array<std::int16_t, 8192U * 2U> discard{};
    std::uint64_t cursor = 0U;
    std::size_t eventIndex = 0U;
    while (cursor < frameCount) {
        while (eventIndex < song.events.size() &&
               timeline.eventFrames[eventIndex] <= cursor) {
            if (!dispatchEvent(synth, song.events[eventIndex], error)) {
                return false;
            }
            ++eventIndex;
        }
        auto next = frameCount;
        if (eventIndex < timeline.eventFrames.size()) {
            next = std::min(next, timeline.eventFrames[eventIndex]);
        }
        if (next <= cursor) {
            continue;
        }
        const auto count = static_cast<unsigned int>(
            std::min<std::uint64_t>(next - cursor, 8192U));
        auto* destination = output == nullptr
            ? discard.data()
            : output->data() + static_cast<std::size_t>(cursor) * 2U;
        resampler.getOutputSamples(destination, count);
        cursor += count;
    }
    return true;
}

class Mt32MmdStream final : public MmdPcmStream {
public:
    explicit Mt32MmdStream(int sampleRate) : sampleRate_(sampleRate) {}
    bool startSong(std::span<const std::uint8_t> data, std::string& error) override {
        if (!stopSong(error)) return false;
        auto song = parseMmdSong(data, &error);
        if (!song || song->events.empty()) { if (error.empty()) error = "Empty MT-32 MMD"; return false; }
        auto timeline = buildMmdRenderTimeline(*song, sampleRate_, 600U, &error);
        if (!timeline) return false;
        if (!MmdPlaybackCursor::resetChannelControllers([this](const MmdEvent& event, std::string& err) {
                return dispatchEvent(synth, event, err);
            }, error)) return false;
        cursor_.emplace(std::move(*song), std::move(*timeline), tickPhase_);
        return true;
    }
    bool stopSong(std::string& error) override {
        if (!cursor_) return true;
        if (!cursor_->releaseNotes([this](const MmdEvent& event, std::string& err) {
                return dispatchEvent(synth, event, err);
            }, error)) return false;
        tickPhase_ = cursor_->tickPhase();
        cursor_.reset();
        // Drain queued stop messages before the next song. This is a bounded
        // host compatibility delay, not a claim about the MMD driver latency.
        std::array<std::int16_t, 1024U * 2U> discard{};
        auto remaining = static_cast<unsigned>(sampleRate_) / 10U;
        while (remaining) {
            auto count = std::min(remaining, 1024U);
            resampler->getOutputSamples(discard.data(), count);
            remaining -= count;
        }
        return true;
    }
    // Lifetime order is ROM pair, synth, converter; destruction is reversed.
    RomPair pair;
    MT32Emu::Synth synth;
    std::unique_ptr<MT32Emu::SampleRateConverter> resampler;
    void beginFade(unsigned elapsedHostTicks) override { if (cursor_) cursor_->beginFade(elapsedHostTicks); }
    std::uint64_t totalFrames() const noexcept override { return cursor_ ? cursor_->totalFrames() : 0U; }
    bool render(std::span<std::int16_t> stereo, std::size_t& produced,
                std::string& error) override {
        if (!cursor_) { produced = 0; return true; }
        return cursor_->render(stereo, produced,
            [this](const MmdEvent& event, std::string& err) {
                return dispatchEvent(synth, event, err);
            },
            [this](std::span<std::int16_t> out, std::string&) {
                resampler->getOutputSamples(out.data(), static_cast<unsigned int>(out.size()/2U));
                return true;
            }, error);
    }
private:
    int sampleRate_;
    std::optional<MmdPlaybackCursor> cursor_;
    unsigned tickPhase_{};
};

} // namespace
#endif

bool mt32MmdBackendReady(std::span<const std::uint8_t> initMmd,
                         int sampleRate, std::string& error) {
    return bool(createMt32MmdDevice(initMmd, sampleRate, error));
}

std::unique_ptr<MmdPcmStream> createMt32MmdDevice(
    std::span<const std::uint8_t> initMmd, int sampleRate, std::string& error) {
#ifndef PM2X_HAS_MT32EMU
    (void)initMmd; (void)sampleRate;
    error = "MT-32 support requires a build linked with libmt32emu";
    return {};
#else
    if (sampleRate < 8000 || sampleRate > 192000 || initMmd.empty()) {
        error = "MT-32 initialization requires a valid SDL sample rate and INITMT.MMD";
        return {};
    }
    std::string parseError;
    const auto initSong = parseMmdSong(initMmd, &parseError);
    if (!initSong || initSong->events.empty() || initSong->loops()) {
        error = "MT-32 INITMT.MMD is invalid: " + parseError;
        return {};
    }
    const auto initTimeline = buildMmdRenderTimeline(*initSong, sampleRate, 60U, &parseError);
    if (!initTimeline) { error = "MT-32 INITMT timeline is invalid: " + parseError; return {}; }
    auto stream = std::make_unique<Mt32MmdStream>(sampleRate);
    if (!openRomPair(stream->pair, error)) return {};
    if (!stream->synth.open(*stream->pair.controlImage, *stream->pair.pcmImage)) {
        error = "MT-32 ROM pair is incompatible or synth initialization failed";
        return {};
    }
    stream->resampler = std::make_unique<MT32Emu::SampleRateConverter>(
        stream->synth, static_cast<double>(sampleRate),
        MT32Emu::SamplerateConversionQuality_GOOD);
    if (!MmdPlaybackCursor::resetChannelControllers([&](const MmdEvent& e, std::string& err) {
            return dispatchEvent(stream->synth, e, err);
        }, error)) return {};
    if (!renderRange(stream->synth, *stream->resampler, *initSong, *initTimeline,
                     initTimeline->totalFrames, nullptr, error)) return {};
    error.clear();
    return stream;
#endif
}

} // namespace pm2
