#include "pm2/fluid_gm.hpp"

#include "pm2/mmd_player.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <limits>
#ifdef PM2X_R36S_PORT
#include <iostream>
#endif
#include <utility>
#include <string>
#include <vector>

#ifdef _WIN32
#include <windows.h>
#else
#include <dlfcn.h>
#endif

namespace pm2 {
namespace {

class Library {
public:
    Library() {
#ifdef _WIN32
        handle_ = LoadLibraryA("libfluidsynth-3.dll");
        if (!handle_) {
            handle_ = LoadLibraryA("libfluidsynth.dll");
        }
#else
        int flags = RTLD_NOW | RTLD_LOCAL;
#if defined(PM2X_R36S_PORT) && defined(RTLD_NODELETE)
        // GS can use OpenMP worker threads. Keep their code mapped through
        // process shutdown, after the last synth instance has been destroyed.
        flags |= RTLD_NODELETE;
#endif
        handle_ = dlopen("libfluidsynth.so.3", flags);
        if (!handle_) {
            handle_ = dlopen("libfluidsynth.so", flags);
        }
#endif
    }

    ~Library() {
#ifdef _WIN32
        if (handle_) {
            FreeLibrary(handle_);
        }
#else
        if (handle_) {
            dlclose(handle_);
        }
#endif
    }

    Library(const Library&) = delete;
    Library& operator=(const Library&) = delete;

    void* lookup(const char* name) const {
        if (!handle_) {
            return nullptr;
        }
#ifdef _WIN32
        return reinterpret_cast<void*>(GetProcAddress(handle_, name));
#else
        return dlsym(handle_, name);
#endif
    }

    bool available() const { return handle_ != nullptr; }

private:
#ifdef _WIN32
    HMODULE handle_{};
#else
    void* handle_{};
#endif
};

struct FluidApi {
    using NewSettings = void* (*)();
    using SetNum = int (*)(void*, const char*, double);
    using SetInt = int (*)(void*, const char*, int);
    using NewSynth = void* (*)(void*);
    using LoadSf = int (*)(void*, const char*, int);
    using NoteOn = int (*)(void*, int, int, int);
    using NoteOff = int (*)(void*, int, int);
    using ProgramChange = int (*)(void*, int, int);
    using ControlChange = int (*)(void*, int, int, int);
    using PitchBend = int (*)(void*, int, int);
    using ChannelPressure = int (*)(void*, int, int);
    using KeyPressure = int (*)(void*, int, int, int);
    using SystemReset = int (*)(void*);
    using SysEx = int (*)(void*, const char*, int, char*, int*, int*, int);
    using Write = int (*)(void*, int, void*, int, int, void*, int, int);
    using Delete = void (*)(void*);

    NewSettings newSettings{};
    SetNum setNum{};
    SetInt setInt{};
    NewSynth newSynth{};
    LoadSf loadSf{};
    NoteOn noteOn{};
    NoteOff noteOff{};
    ProgramChange programChange{};
    ControlChange controlChange{};
    PitchBend pitchBend{};
    ChannelPressure channelPressure{};
    KeyPressure keyPressure{};
    SystemReset systemReset{};
    SysEx sysex{};
    Write write{};
    Delete deleteSynth{};
    Delete deleteSettings{};

    explicit FluidApi(const Library& library) {
        newSettings =
            reinterpret_cast<NewSettings>(library.lookup("new_fluid_settings"));
        setNum =
            reinterpret_cast<SetNum>(library.lookup("fluid_settings_setnum"));
        setInt = reinterpret_cast<SetInt>(library.lookup("fluid_settings_setint"));
        newSynth =
            reinterpret_cast<NewSynth>(library.lookup("new_fluid_synth"));
        loadSf =
            reinterpret_cast<LoadSf>(library.lookup("fluid_synth_sfload"));
        noteOn =
            reinterpret_cast<NoteOn>(library.lookup("fluid_synth_noteon"));
        noteOff =
            reinterpret_cast<NoteOff>(library.lookup("fluid_synth_noteoff"));
        programChange = reinterpret_cast<ProgramChange>(
            library.lookup("fluid_synth_program_change"));
        controlChange =
            reinterpret_cast<ControlChange>(library.lookup("fluid_synth_cc"));
        pitchBend =
            reinterpret_cast<PitchBend>(library.lookup("fluid_synth_pitch_bend"));
        channelPressure = reinterpret_cast<ChannelPressure>(
            library.lookup("fluid_synth_channel_pressure"));
        keyPressure = reinterpret_cast<KeyPressure>(
            library.lookup("fluid_synth_key_pressure"));
        systemReset = reinterpret_cast<SystemReset>(
            library.lookup("fluid_synth_system_reset"));
        sysex = reinterpret_cast<SysEx>(library.lookup("fluid_synth_sysex"));
        write = reinterpret_cast<Write>(
            library.lookup("fluid_synth_write_s16"));
        deleteSynth = reinterpret_cast<Delete>(
            library.lookup("delete_fluid_synth"));
        deleteSettings = reinterpret_cast<Delete>(
            library.lookup("delete_fluid_settings"));
    }

    bool valid() const {
        return newSettings && setNum && newSynth && loadSf && noteOn &&
               noteOff && programChange && controlChange && pitchBend &&
               channelPressure && keyPressure && systemReset && sysex &&
               write && deleteSynth && deleteSettings;
    }
};

struct FluidInstance {
    FluidApi* api{};
    void* settings{};
    void* synth{};

    ~FluidInstance() {
        if (synth != nullptr) {
            api->deleteSynth(synth);
        }
        if (settings != nullptr) {
            api->deleteSettings(settings);
        }
    }

    FluidInstance() = default;
    FluidInstance(const FluidInstance&) = delete;
    FluidInstance& operator=(const FluidInstance&) = delete;
};

Library& fluidLibrary() {
    // Keep FluidSynth loaded for process lifetime. Unloading libinstpatch after
    // use can invalidate GLib type registrations in some distributions.
    static Library library;
    return library;
}

FluidApi& fluidApi() {
    static FluidApi api(fluidLibrary());
    return api;
}

bool soundFontExists(const std::filesystem::path& soundFont) {
    std::error_code error;
    return std::filesystem::is_regular_file(soundFont, error) && !error;
}

bool openFluidInstance(FluidApi& api,
                       const std::filesystem::path& soundFont,
                       int sampleRate, FluidInstance& instance,
                       std::string& error) {
    if (!api.valid()) {
        error = "GM requires a complete FluidSynth MIDI, SysEx and PCM API";
        return false;
    }
    if (!soundFontExists(soundFont)) {
        error = "GM SoundFont path not found (PM2X_GM_SF2): " +
                soundFont.string();
        return false;
    }
    instance.api = &api;
    instance.settings = api.newSettings();
    if (instance.settings == nullptr) {
        error = "GM FluidSynth settings allocation failed";
        return false;
    }
    if (api.setNum(instance.settings, "synth.sample-rate",
                   static_cast<double>(sampleRate)) != 0) {
        error = "GM FluidSynth rejected the SDL sample rate";
        return false;
    }
#ifdef PM2X_R36S_PORT
    const bool parallel = api.setInt && api.setInt(instance.settings, "synth.cpu-cores", 2) == 0;
    std::cerr << "R36S GS synth cores=" << (parallel ? 2 : 1) << " rate=" << sampleRate << '\n';
#endif
    instance.synth = api.newSynth(instance.settings);
    if (instance.synth == nullptr) {
        error = "GM FluidSynth synth allocation failed";
        return false;
    }
    const auto path = soundFont.string();
    if (api.loadSf(instance.synth, path.c_str(), 1) < 0) {
        error = "GM FluidSynth could not load the user SoundFont: " + path;
        return false;
    }
    if (api.systemReset(instance.synth) != 0) {
        error = "GM FluidSynth system reset failed";
        return false;
    }
    return true;
}

bool dispatchEvent(FluidApi& api, void* synth, const MmdEvent& event,
                   std::string& error) {
    if (event.kind == MmdEventKind::Tempo || event.kind == MmdEventKind::ChannelChange) {
        return true;
    }
    if (event.kind == MmdEventKind::SysEx) {
        if (event.sysex.size() < 2U ||
            event.sysex.size() - 2U >
                static_cast<std::size_t>(std::numeric_limits<int>::max())) {
            error = "GM received an invalid MMD SysEx size";
            return false;
        }
        int responseLength = 0;
        int handled = 0;
        const auto* payload = reinterpret_cast<const char*>(
            event.sysex.data() + 1U);
        const auto length = static_cast<int>(event.sysex.size() - 2U);
        const auto status = api.sysex(synth, payload, length, nullptr,
                                      &responseLength, &handled, 0);
        if (status != 0) {
            error = "FluidSynth rejected an INITGM or MMD SysEx event";
            return false;
        }
        // A MIDI device may ignore a manufacturer extension it does not
        // implement and continue playing subsequent channel events. NP2's
        // VERMOUTH backend follows that behavior for unknown SysEx IDs.
        // FluidSynth's handled flag reports that same non-fatal case.
        (void)handled;
        return true;
    }

    const auto channel = static_cast<int>(event.status & 0x0fU);
    const auto data1 = static_cast<int>(event.data1);
    const auto data2 = static_cast<int>(event.data2);
    int status = -1;
    switch (event.status & 0xf0U) {
    case 0x80U:
        // A note can have finished naturally (e.g. percussion) or been
        // silenced by a controller. A redundant Note Off is not a fatal
        // transport error.
        (void)api.noteOff(synth, channel, data1);
        return true;
    case 0x90U:
        // The MMD driver sends Note On with velocity zero for releases.
        // Treat it exactly like 8n, including already-ended voices.
        if (data2 == 0) {
            (void)api.noteOff(synth, channel, data1);
            return true;
        }
        status = api.noteOn(synth, channel, data1, data2);
        break;
    case 0xa0U:
        status = api.keyPressure(synth, channel, data1, data2);
        break;
    case 0xb0U:
        status = api.controlChange(synth, channel, data1, data2);
        break;
    case 0xc0U:
        status = api.programChange(synth, channel, data1);
        break;
    case 0xd0U:
        status = api.channelPressure(synth, channel, data1);
        break;
    case 0xe0U:
        status = api.pitchBend(synth, channel, data1 | (data2 << 7));
        break;
    default:
        error = "GM received an unsupported decoded MIDI status";
        return false;
    }
    if (status != 0) {
        error = "FluidSynth rejected a decoded MMD channel event";
        return false;
    }
    return true;
}

bool renderRange(FluidApi& api, void* synth, const MmdSong& song,
                 const MmdRenderTimeline& timeline, std::uint64_t frameCount,
                 std::vector<std::int16_t>* output, std::string& error) {
    std::array<std::int16_t, 8192U * 2U> discard{};
    std::uint64_t cursor = 0U;
    std::size_t eventIndex = 0U;
    while (cursor < frameCount) {
        while (eventIndex < song.events.size() &&
               timeline.eventFrames[eventIndex] <= cursor) {
            if (!dispatchEvent(api, synth, song.events[eventIndex], error)) {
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
        const auto count = static_cast<int>(
            std::min<std::uint64_t>(next - cursor, 8192U));
        auto* destination = output == nullptr
            ? discard.data()
            : output->data() + static_cast<std::size_t>(cursor) * 2U;
        if (api.write(synth, count, destination, 0, 2,
                      destination, 1, 2) != 0) {
            error = "FluidSynth PCM rendering failed";
            return false;
        }
        cursor += static_cast<std::uint64_t>(count);
    }
    return true;
}

bool parseInitMmd(std::span<const std::uint8_t> bytes, int sampleRate,
                  MmdSong& song, MmdRenderTimeline& timeline,
                  std::string& error) {
    std::string parseError;
    auto parsed = parseMmdSong(bytes, &parseError);
    if (!parsed || parsed->events.empty() || parsed->loops()) {
        error = "INITGM.MMD is invalid: " + parseError;
        return false;
    }
    auto rendered = buildMmdRenderTimeline(*parsed, sampleRate, 60U,
                                                  &parseError);
    if (!rendered) {
        error = "INITGM timeline is invalid: " + parseError;
        return false;
    }
    song = std::move(*parsed);
    timeline = std::move(*rendered);
    return true;
}

class GmMmdStream final : public MmdPcmStream {
public:
    explicit GmMmdStream(int sampleRate) : sampleRate_(sampleRate) {}
    bool startSong(std::span<const std::uint8_t> data, std::string& error) override {
        if (!stopSong(error)) return false;
        auto song = parseMmdSong(data, &error);
        if (!song || song->events.empty()) { if (error.empty()) error = "Empty GM MMD"; return false; }
        auto timeline = buildMmdRenderTimeline(*song, sampleRate_, 600U, &error);
        if (!timeline) return false;
        if (!MmdPlaybackCursor::resetChannelControllers([this](const MmdEvent& event, std::string& err) {
                return dispatchEvent(*instance.api, instance.synth, event, err);
            }, error)) return false;
        cursor_.emplace(std::move(*song), std::move(*timeline), tickPhase_);
        return true;
    }
    bool stopSong(std::string& error) override {
        if (!cursor_) return true;
        if (!cursor_->releaseNotes([this](const MmdEvent& event, std::string& err) {
                return dispatchEvent(*instance.api, instance.synth, event, err);
            }, error)) return false;
        tickPhase_ = cursor_->tickPhase();
        cursor_.reset();
        return true;
    }
    FluidInstance instance;
    void beginFade(unsigned elapsedHostTicks) override { if (cursor_) cursor_->beginFade(elapsedHostTicks); }
    std::uint64_t totalFrames() const noexcept override { return cursor_ ? cursor_->totalFrames() : 0U; }
    bool render(std::span<std::int16_t> stereo, std::size_t& produced,
                std::string& error) override {
        if (!cursor_) { produced = 0; return true; }
        return cursor_->render(stereo, produced,
            [this](const MmdEvent& event, std::string& err) {
                return dispatchEvent(*instance.api, instance.synth, event, err);
            },
            [this](std::span<std::int16_t> out, std::string& err) {
                if (instance.api->write(instance.synth, static_cast<int>(out.size()/2U),
                                        out.data(), 0, 2, out.data(), 1, 2) != 0) {
                    err = "FluidSynth PCM rendering failed";
                    return false;
                }
                return true;
            }, error);
    }
private:
    int sampleRate_;
    std::optional<MmdPlaybackCursor> cursor_;
    unsigned tickPhase_{};
};

} // namespace

bool gmMmdBackendReady(const std::filesystem::path& soundFont,
                       std::span<const std::uint8_t> initMmd,
                       int sampleRate, std::string& error) {
    return bool(createGmMmdDevice(initMmd, soundFont, sampleRate, error));
}

std::unique_ptr<MmdPcmStream> createGmMmdDevice(
    std::span<const std::uint8_t> initMmd,
    const std::filesystem::path& soundFont, int sampleRate, std::string& error) {
    if (sampleRate < 8000 || sampleRate > 192000 || initMmd.empty()) {
        error = "GM initialization requires a valid SDL sample rate and INITGM.MMD";
        return {};
    }
    MmdSong initSong;
    MmdRenderTimeline initTimeline;
    if (!parseInitMmd(initMmd, sampleRate, initSong, initTimeline, error)) return {};
    auto stream = std::make_unique<GmMmdStream>(sampleRate);
    auto& api = fluidApi();
    if (!openFluidInstance(api, soundFont, sampleRate, stream->instance, error)) return {};
    if (!MmdPlaybackCursor::resetChannelControllers([&](const MmdEvent& e, std::string& err) {
            return dispatchEvent(api, stream->instance.synth, e, err);
        }, error)) return {};
    if (!renderRange(api, stream->instance.synth, initSong, initTimeline,
                     initTimeline.totalFrames, nullptr, error)) return {};
    error.clear();
    return stream;
}

} // namespace pm2
