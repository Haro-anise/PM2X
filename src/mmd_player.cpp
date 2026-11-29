#include "pm2/mmd_player.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <limits>
#include <numeric>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

namespace pm2 {
namespace {

constexpr std::size_t kTrackCount = 18U;
constexpr std::size_t kHeaderSize = 0x4aU;
constexpr std::size_t kUserSysexCount = 8U;
constexpr std::size_t kMaxTrackCommands = 1'000'000U;
constexpr std::size_t kMaxSongEvents = 1'000'000U;
constexpr std::uint64_t kMaxLoopPeriodTicks = 1'000'000U;
constexpr std::uint64_t kMaxRenderedLoopTicks = 2'000'000U;
constexpr std::size_t kMaxSysexBytes = 16'384U;
constexpr std::size_t kMaxLoopDepth = 8U;

using Command = std::array<std::uint8_t, 4>;
struct UserSysexRange { std::size_t start{}, end{}; };
using UserSysexTable = std::array<std::optional<UserSysexRange>, kUserSysexCount>;

std::uint16_t readLe16(std::span<const std::uint8_t> bytes, std::size_t offset) {
    return static_cast<std::uint16_t>(bytes[offset]) |
           static_cast<std::uint16_t>(
               static_cast<std::uint16_t>(bytes[offset + 1U]) << 8U);
}

void setError(std::string* error, std::string value) {
    if (error != nullptr) {
        *error = std::move(value);
    }
}

std::string trackError(std::size_t track, std::size_t position,
                       const std::string& message) {
    std::ostringstream stream;
    stream << "MMD track " << (track + 1U) << " at 0x" << std::hex << position
           << ": " << message;
    return stream.str();
}

int signedTrackTranspose(std::uint8_t value) {
    if ((value & 0x80U) != 0U) {
        return 0;
    }
    return (value & 0x40U) != 0U ? static_cast<int>(value) - 0x80
                                 : static_cast<int>(value);
}

bool isInfiniteLoopCount(std::uint8_t count) {
    // PC-98 2.2g MMD.COM 09c7-0a0c: nonzero unsigned count decrements to zero.
    return count == 0U;
}

struct LoopFrame {
    std::size_t startPosition{};
    std::uint64_t startTick{};
    Command commandCache{};
    std::uint16_t completedPasses{};
    std::uint8_t limit{};
};

struct TrackHeader {
    std::size_t start{};
    std::size_t end{};
    std::uint8_t transpose{};
    std::uint8_t channel{};
};

struct TrackParseResult {
    std::vector<MmdEvent> events;
    bool hasInfiniteLoop{};
    std::uint64_t loopStartTick{};
    std::uint64_t loopEndTick{};
    std::uint64_t finalTick{};
    std::uint64_t lastEventTick{};
    std::optional<std::uint64_t> fadeEndTick; // resident pointer already at physical FE
};

struct TrackParseOptions {
    std::optional<std::uint64_t> infiniteLoopHorizon;
};

bool appendMidiEvent(TrackParseResult& result, std::uint32_t& order,
                     std::size_t track, std::uint64_t tick, std::uint8_t channel,
                     std::uint8_t status, std::uint8_t data1, std::uint8_t data2,
                     std::string* error, std::size_t position) {
    if (channel >= 16U) {
        return true;
    }
    if (data1 >= 0x80U || data2 >= 0x80U) {
        setError(error, trackError(track, position,
                                   "MIDI data byte is outside the 7-bit range"));
        return false;
    }
    if (result.events.size() >= kMaxSongEvents) {
        setError(error, "MMD event limit reached");
        return false;
    }
    MmdEvent event;
    event.tick = tick;
    event.order = order++;
    event.track = static_cast<std::uint8_t>(track);
    event.kind = MmdEventKind::Midi;
    event.status = static_cast<std::uint8_t>(status | (channel & 0x0fU));
    event.data1 = data1;
    event.data2 = data2;
    result.events.push_back(std::move(event));
    result.lastEventTick = std::max(result.lastEventTick, tick);
    return true;
}

bool appendSysExEvent(TrackParseResult& result, std::uint32_t& order,
                      std::size_t track, std::uint64_t tick,
                      std::vector<std::uint8_t> bytes, std::string* error,
                      std::size_t position) {
    if (bytes.size() < 2U || bytes.front() != 0xf0U || bytes.back() != 0xf7U) {
        setError(error, trackError(track, position,
                                   "MMD SysEx is not a complete F0..F7 message"));
        return false;
    }
    if (bytes.size() > kMaxSysexBytes) {
        setError(error, trackError(track, position, "MMD SysEx exceeds the size limit"));
        return false;
    }
    for (std::size_t i = 1U; i + 1U < bytes.size(); ++i) {
        if (bytes[i] >= 0x80U) {
            setError(error, trackError(track, position,
                                       "MMD SysEx contains an invalid 8-bit data byte"));
            return false;
        }
    }
    if (result.events.size() >= kMaxSongEvents) {
        setError(error, "MMD event limit reached");
        return false;
    }
    MmdEvent event;
    event.tick = tick;
    event.order = order++;
    event.track = static_cast<std::uint8_t>(track);
    event.kind = MmdEventKind::SysEx;
    event.sysex = std::move(bytes);
    result.events.push_back(std::move(event));
    result.lastEventTick = std::max(result.lastEventTick, tick);
    return true;
}

bool appendTempoEvent(TrackParseResult& result, std::uint32_t& order,
                      std::size_t track, std::uint64_t tick,
                      std::uint8_t multiplier, std::uint8_t interpolation,
                      std::string* error, std::size_t position) {
    if (multiplier == 0U) {
        setError(error, trackError(track, position, "MMD tempo multiplier is zero"));
        return false;
    }
    if (interpolation != 0U) {
        setError(error, trackError(
            track, position,
            "MMD gradual E7 tempo interpolation is not implemented"));
        return false;
    }
    if (result.events.size() >= kMaxSongEvents) {
        setError(error, "MMD event limit reached");
        return false;
    }
    MmdEvent event;
    event.tick = tick;
    event.order = order++;
    event.track = static_cast<std::uint8_t>(track);
    event.kind = MmdEventKind::Tempo;
    event.tempoMultiplier = multiplier;
    event.tempoInterpolation = interpolation;
    result.events.push_back(std::move(event));
    result.lastEventTick = std::max(result.lastEventTick, tick);
    return true;
}

bool expandRcpSysEx(std::span<const std::uint8_t> source,
                    std::uint8_t parameter1, std::uint8_t parameter2,
                    std::uint8_t channel, std::vector<std::uint8_t>& message,
                    std::string* error, std::size_t track,
                    std::size_t position) {
    message.clear();
    message.push_back(0xf0U);
    std::uint8_t checksum = 0U;
    bool terminated = false;

    for (const auto sourceByte : source) {
        auto value = sourceByte;
        if ((value & 0x80U) != 0U) {
            switch (value) {
            case 0x80U:
                value = parameter1;
                break;
            case 0x81U:
                value = parameter2;
                break;
            case 0x82U:
                value = channel;
                break;
            case 0x83U:
                checksum = 0U;
                continue;
            case 0x84U:
                value = static_cast<std::uint8_t>((0x100U - checksum) & 0x7fU);
                break;
            case 0xf7U:
                message.push_back(0xf7U);
                terminated = true;
                break;
            default:
                setError(error, trackError(
                    track, position,
                    "unknown high-bit token in MMD RCP SysEx template"));
                return false;
            }
            if (terminated) {
                break;
            }
        }
        message.push_back(value);
        checksum = static_cast<std::uint8_t>(checksum + value);
        if (message.size() > kMaxSysexBytes) {
            setError(error, trackError(track, position, "MMD SysEx exceeds the size limit"));
            return false;
        }
    }

    if (!terminated) {
        setError(error, trackError(track, position, "MMD SysEx template has no F7 terminator"));
        return false;
    }
    return true;
}

bool emitRcpSysEx(TrackParseResult& result, std::uint32_t& order,
                  std::size_t track, std::uint64_t tick, std::uint8_t channel,
                  std::span<const std::uint8_t> source, std::uint8_t parameter1,
                  std::uint8_t parameter2, std::string* error,
                  std::size_t position) {
    if (channel >= 16U) {
        return true;
    }
    // An empty F7 template is a no-op in KAJA MMD, not an F0/F7 packet.
    if (!source.empty() && source.front() == 0xf7U) return true;
    std::vector<std::uint8_t> message;
    if (!expandRcpSysEx(source, parameter1, parameter2, channel, message,
                        error, track, position)) {
        return false;
    }
    return appendSysExEvent(result, order, track, tick, std::move(message),
                            error, position);
}

bool emitManufacturerSysEx(TrackParseResult& result, std::uint32_t& order,
                           std::size_t track, std::uint64_t tick,
                           std::uint8_t channel,
                           std::initializer_list<std::uint8_t> body,
                           std::string* error, std::size_t position) {
    if (channel >= 16U) {
        return true;
    }
    std::vector<std::uint8_t> message;
    message.reserve(body.size() + 2U);
    message.push_back(0xf0U);
    message.insert(message.end(), body.begin(), body.end());
    message.push_back(0xf7U);
    return appendSysExEvent(result, order, track, tick, std::move(message),
                            error, position);
}

bool parseTrack(std::span<const std::uint8_t> bytes,
                const TrackHeader& header, std::size_t track,
                int globalTranspose, const UserSysexTable& userSysex,
                const TrackParseOptions& options, TrackParseResult& result,
                std::string* error) {
    auto position = header.start;
    std::uint64_t tick = 0U;
    std::size_t commandCount = 0U;
    bool ended = false;
    auto channel = header.channel;
    const auto transpose = ((header.transpose & 0x80U) != 0U)
                              ? 0
                              : globalTranspose + signedTrackTranspose(header.transpose);
    Command command{};
    std::vector<LoopFrame> loops;
    // Resident 05b0..0659: sixteen pitch/gate slots, allocated from the
    // highest free index. Ordinary expirations follow track commands.
    struct Gate { std::uint8_t pitch{}; std::size_t release{}; };
    std::array<std::optional<Gate>, 16> gates{};
    std::uint32_t eventOrder = 0U;
    std::uint8_t rolandDevice = 0x10U;
    std::uint8_t rolandModel = 0x16U;
    std::uint8_t rolandAddressHigh = 0x10U;
    std::uint8_t rolandAddressMiddle = 0x00U;

    auto releaseGates = [&] {
        for (auto& gate : gates) {
            if (!gate) continue;
            auto& off = result.events[gate->release];
            off.tick = tick;
            off.order = eventOrder++;
            off.releaseAfterCommands = false; // explicit FE/E6 release in command order
            gate.reset();
        }
    };

    while (position < header.end && !ended) {
        if (result.hasInfiniteLoop && options.infiniteLoopHorizon &&
            tick >= *options.infiniteLoopHorizon) {
            ended = true;
            break;
        }
        if (commandCount++ >= kMaxTrackCommands) {
            setError(error, trackError(track, position, "MMD track command limit reached"));
            return false;
        }
        for (auto& gate : gates) {
            if (gate && result.events[gate->release].tick < tick) gate.reset();
        }
        const auto commandPosition = position;
        const auto encoded = bytes[position++];
        // Retail FE is a one-byte terminator, including empty/muted tracks.
        if (encoded == 0xfeU) {
            releaseGates();
            ended = true;
            break;
        }
        if (encoded >= 0x80U && encoded <= 0x8fU) {
            auto mask = static_cast<std::uint8_t>(encoded & 0x0fU);
            for (std::size_t field = 0; field < command.size(); ++field,
                                     mask = static_cast<std::uint8_t>(mask << 1U)) {
                if ((mask & 0x08U) == 0U) {
                    continue;
                }
                if (position >= header.end) {
                    setError(error, trackError(track, commandPosition,
                                               "compressed MMD command is truncated"));
                    return false;
                }
                command[field] = bytes[position++];
            }
        } else {
            if (header.end - position < 3U) {
                setError(error, trackError(track, commandPosition,
                                           "MMD command is truncated"));
                return false;
            }
            command[0] = encoded;
            command[1] = bytes[position++];
            command[2] = bytes[position++];
            command[3] = bytes[position++];
        }

        const auto type = command[0];
        const auto delay = (type == 0xf8U || type == 0xf9U || type == 0xfeU) ? 0U : command[1];
        if (type <= 0x7fU) {
            if (command[2] != 0U && command[3] != 0U && channel < 16U) {
                if (tick > std::numeric_limits<std::uint64_t>::max() - command[2]) {
                    setError(error, trackError(track, commandPosition,
                                               "MMD note time overflows"));
                    return false;
                }
                const auto note = static_cast<std::uint8_t>(static_cast<int>(type) + transpose);
                // The resident uses zero as its empty pitch sentinel, wraps
                // gate+1 to a byte, and has no safe overflow-slot fallback.
                // Reject those unsafe cases rather than fabricate MIDI output.
                if (note == 0U || note >= 128U || command[2] == 255U) {
                    setError(error, trackError(track, commandPosition,
                        "MMD pitch sentinel, invalid transposed pitch or gate overflow"));
                    return false;
                }
                const auto noteEnd = tick + command[2];
                std::optional<std::size_t> matching, freeSlot;
                for (std::size_t i = 0; i < gates.size(); ++i) {
                    if (!gates[i]) freeSlot = i;
                    else if (gates[i]->pitch == note) { matching = i; break; }
                }
                if (matching && result.events[gates[*matching]->release].tick > tick) {
                    result.events[gates[*matching]->release].tick = noteEnd;
                } else {
                    const auto slot = matching ? matching : freeSlot;
                    if (!slot) {
                        setError(error, trackError(track, commandPosition,
                            "MMD exceeds sixteen occupied note slots"));
                        return false;
                    }
                    if (matching) {
                        // Counter == 1: immediate old Note Off, then retrigger.
                        auto& off = result.events[gates[*slot]->release];
                        off.order = eventOrder++;
                        off.releaseAfterCommands = false;
                    }
                    if (!appendMidiEvent(result, eventOrder, track, tick, channel,
                                         0x90U, note, command[3], error, commandPosition) ||
                        !appendMidiEvent(result, eventOrder, track, noteEnd, channel,
                                         0x90U, note, 0U, error, commandPosition)) return false;
                    auto& off = result.events.back();
                    off.releaseAfterCommands = true;
                    off.order = static_cast<std::uint32_t>(*slot);
                    gates[*slot] = Gate{note, result.events.size() - 1U};
                }
            }
        } else if (type == 0x98U) {
            const auto sysexStart = position;
            while (position < header.end && bytes[position] != 0xf7U &&
                   position - sysexStart < kMaxSysexBytes) {
                ++position;
            }
            if (position >= header.end || bytes[position] != 0xf7U) {
                setError(error, trackError(track, commandPosition,
                                           "inline MMD SysEx has no F7 terminator"));
                return false;
            }
            const auto sysexLength = position - sysexStart + 1U;
            if (channel < 16U &&
                !emitRcpSysEx(result, eventOrder, track, tick, channel,
                              bytes.subspan(sysexStart, sysexLength), command[2],
                              command[3], error, commandPosition)) {
                return false;
            }
            position = sysexStart + sysexLength;
        } else if (type >= 0x90U && type <= 0x97U) {
            if (channel >= 16U) {
                // The source driver skips User SysEx on a muted track.
                // Unlike command 98, the referenced data is out of line, so
                // there is no in-track payload to advance over.
            } else {
                const auto slot = static_cast<std::size_t>(type & 0x07U);
                if (!userSysex[slot]) {
                    setError(error, trackError(
                        track, commandPosition,
                        "MMD references an undefined User SysEx slot"));
                    return false;
                }
                const auto sysexStart = userSysex[slot]->start;
                const auto sysexLimit = userSysex[slot]->end;
                if (sysexStart >= bytes.size()) {
                    setError(error, trackError(
                        track, commandPosition,
                        "User SysEx pointer is outside the MMD resource"));
                    return false;
                }
                auto sysexEnd = sysexStart;
                while (sysexEnd < sysexLimit && bytes[sysexEnd] != 0xf7U &&
                       sysexEnd - sysexStart < kMaxSysexBytes) {
                    ++sysexEnd;
                }
                if (sysexEnd >= sysexLimit || bytes[sysexEnd] != 0xf7U) {
                    setError(error, trackError(
                        track, commandPosition,
                        "User SysEx slot has no F7 terminator"));
                    return false;
                }
                if (!emitRcpSysEx(
                        result, eventOrder, track, tick, channel,
                        bytes.subspan(sysexStart, sysexEnd - sysexStart + 1U),
                        command[2], command[3], error, commandPosition)) {
                    return false;
                }
            }
        } else if (type >= 0xc0U && type <= 0xcfU) {
            const auto p1 = command[2];
            const auto p2 = command[3];
            switch (type) {
            case 0xc0U: case 0xc1U: case 0xc2U: case 0xc3U:
            case 0xc7U: case 0xc8U: case 0xc9U:
            case 0xccU: case 0xcdU: case 0xceU: {
                constexpr std::array<std::uint8_t, 16> kYamahaCommands{
                    0x08U, 0x00U, 0x04U, 0x11U, 0xffU, 0x15U, 0xffU, 0x12U,
                    0x13U, 0x10U, 0xffU, 0xffU, 0x1bU, 0x18U, 0x19U, 0x1aU};
                if (kYamahaCommands[type & 0x0fU] == 0xffU) {
                    setError(error, trackError(track, commandPosition,
                                               "unsupported Yamaha MMD subcommand"));
                    return false;
                }
                if (!emitManufacturerSysEx(
                        result, eventOrder, track, tick, channel,
                        {0x43U, static_cast<std::uint8_t>(0x10U | channel),
                         static_cast<std::uint8_t>(kYamahaCommands[type & 0x0fU] |
                                                   (p1 >> 7U)),
                         p1, p2},
                        error, commandPosition)) {
                    return false;
                }
                break;
            }
            case 0xc5U:
                if (p1 < 0x40U) {
                    if (!emitManufacturerSysEx(
                            result, eventOrder, track, tick, channel,
                            {0x43U, static_cast<std::uint8_t>(0x10U | channel),
                             0x15U, p1, p2,
                             static_cast<std::uint8_t>(p2 & 0x0fU),
                             static_cast<std::uint8_t>(p2 >> 4U)},
                            error, commandPosition)) {
                        return false;
                    }
                } else if (!emitManufacturerSysEx(
                               result, eventOrder, track, tick, channel,
                               {0x43U, static_cast<std::uint8_t>(0x10U | channel),
                                0x15U, p1,
                                static_cast<std::uint8_t>(p2 & 0x0fU),
                                static_cast<std::uint8_t>(p2 >> 4U)},
                               error, commandPosition)) {
                    return false;
                }
                break;
            case 0xc6U:
                if (!emitManufacturerSysEx(
                        result, eventOrder, track, tick, channel,
                        {0x43U, 0x75U, channel, 0x10U, p1, p2},
                        error, commandPosition)) {
                    return false;
                }
                break;
            case 0xcaU: case 0xcbU:
                if (!emitManufacturerSysEx(
                        result, eventOrder, track, tick, channel,
                        {0x43U, static_cast<std::uint8_t>(0x10U | channel),
                         static_cast<std::uint8_t>(0x7bU + (type - 0xcaU)),
                         p1, p2},
                        error, commandPosition)) {
                    return false;
                }
                break;
            case 0xcfU:
                if (p1 < 0x1bU || p1 >= 0x60U) {
                    if (!emitManufacturerSysEx(
                            result, eventOrder, track, tick, channel,
                            {0x43U, static_cast<std::uint8_t>(0x10U | channel),
                             0x1aU, p1, p2},
                            error, commandPosition)) {
                        return false;
                    }
                } else if (!emitManufacturerSysEx(
                               result, eventOrder, track, tick, channel,
                               {0x43U, static_cast<std::uint8_t>(0x10U | channel),
                                0x1aU, p1,
                                static_cast<std::uint8_t>(p2 >> 7U),
                                static_cast<std::uint8_t>(p2 & 0x7fU)},
                               error, commandPosition)) {
                    return false;
                }
                break;
            default:
                setError(error, trackError(track, commandPosition,
                                           "unknown Yamaha MMD command"));
                return false;
            }
        } else {
            switch (type) {
            case 0xdcU:
                if (!emitManufacturerSysEx(
                        result, eventOrder, track, tick, channel,
                        {0x41U, 0x32U, channel, command[2], command[3]},
                        error, commandPosition)) {
                    return false;
                }
                break;
            case 0xddU:
                rolandAddressHigh = command[2];
                rolandAddressMiddle = command[3];
                break;
            case 0xdeU: {
                const auto addressLow = command[2];
                const auto data = command[3];
                const auto sum = static_cast<std::uint8_t>(
                    rolandAddressHigh + rolandAddressMiddle + addressLow + data);
                const auto checksum = static_cast<std::uint8_t>((0x100U - sum) & 0x7fU);
                if (!emitManufacturerSysEx(
                        result, eventOrder, track, tick, channel,
                        {0x41U, rolandDevice, rolandModel, 0x12U,
                         rolandAddressHigh, rolandAddressMiddle, addressLow,
                         data, checksum},
                        error, commandPosition)) {
                    return false;
                }
                break;
            }
            case 0xdfU:
                rolandDevice = command[2];
                rolandModel = command[3];
                break;
            case 0xe2U:
                if (!appendMidiEvent(result, eventOrder, track, tick, channel,
                                     0xb0U, 0x00U, command[3], error,
                                     commandPosition) ||
                    !appendMidiEvent(result, eventOrder, track, tick, channel,
                                     0xb0U, 0x20U, 0x00U, error,
                                     commandPosition) ||
                    !appendMidiEvent(result, eventOrder, track, tick, channel,
                                     0xc0U, command[2], 0x00U, error,
                                     commandPosition)) {
                    return false;
                }
                break;
            case 0xe6U:
                // 0b0d: release old channel gates before changing channel.
                releaseGates();
                channel = static_cast<std::uint8_t>((command[2] - 1U) & 0x0fU);
                if (result.events.size() >= kMaxSongEvents) {
                    setError(error, "MMD event limit reached");
                    return false;
                }
                {
                    MmdEvent event;
                    event.tick = tick; event.order = eventOrder++;
                    event.track = static_cast<std::uint8_t>(track);
                    event.kind = MmdEventKind::ChannelChange;
                    event.data1 = channel;
                    result.events.push_back(std::move(event));
                }
                break;
            case 0xe7U:
                if (!appendTempoEvent(result, eventOrder, track, tick, command[2],
                                      command[3], error, commandPosition)) {
                    return false;
                }
                break;
            case 0xeaU:
                if (!appendMidiEvent(result, eventOrder, track, tick, channel,
                                     0xd0U, command[2], 0x00U, error,
                                     commandPosition)) {
                    return false;
                }
                break;
            case 0xebU:
                if (!appendMidiEvent(result, eventOrder, track, tick, channel,
                                     0xb0U, command[2], command[3], error,
                                     commandPosition)) {
                    return false;
                }
                break;
            case 0xecU:
                if (!appendMidiEvent(result, eventOrder, track, tick, channel,
                                     0xc0U, command[2], 0x00U, error,
                                     commandPosition)) {
                    return false;
                }
                break;
            case 0xedU:
                if (!appendMidiEvent(result, eventOrder, track, tick, channel,
                                     0xa0U, command[2], command[3], error,
                                     commandPosition)) {
                    return false;
                }
                break;
            case 0xeeU:
                if (!appendMidiEvent(result, eventOrder, track, tick, channel,
                                     0xe0U, command[2], command[3], error,
                                     commandPosition)) {
                    return false;
                }
                break;
            case 0xf8U: {
                if (loops.empty()) {
                    setError(error, trackError(track, commandPosition,
                                               "MMD loop end has no matching loop start"));
                    return false;
                }
                auto& loop = loops.back();
                ++loop.completedPasses;
                loop.limit = command[1];
                if (isInfiniteLoopCount(loop.limit)) {
                    const auto period = tick - loop.startTick;
                    if (period == 0U) {
                        setError(error, trackError(track, commandPosition,
                                                   "MMD infinite loop has zero duration"));
                        return false;
                    }
                    if (!result.hasInfiniteLoop) {
                        result.hasInfiniteLoop = true;
                        result.loopStartTick = loop.startTick;
                        result.loopEndTick = tick;
                    }
                    if (!options.infiniteLoopHorizon ||
                        tick >= *options.infiniteLoopHorizon) {
                        ended = true;
                    } else {
                        position = loop.startPosition;
                        command = loop.commandCache;
                    }
                } else if (loop.completedPasses < loop.limit) {
                    position = loop.startPosition;
                    command = loop.commandCache;
                } else {
                    loops.pop_back();
                }
                break;
            }
            case 0xf9U:
                if (loops.size() >= kMaxLoopDepth) {
                    setError(error, trackError(track, commandPosition,
                                               "MMD loop nesting exceeds the supported depth"));
                    return false;
                }
                if (!loops.empty() &&
                    loops.back().startPosition == position) {
                    setError(error, trackError(track, commandPosition,
                                               "MMD has a zero-length nested loop"));
                    return false;
                }
                loops.push_back(LoopFrame{position, tick, command, 0U,
                                          0U});
                break;
            case 0xfeU:
                releaseGates();
                ended = true;
                break;
            case 0xffU:
                // Dispatch-table FF points to normal step processing (061e).
                break;
            default: {
                std::ostringstream message;
                message << "unsupported MMD command 0x" << std::hex
                        << static_cast<unsigned int>(type);
                setError(error, trackError(track, commandPosition, message.str()));
                return false;
            }
            }
        }

        if (tick > std::numeric_limits<std::uint64_t>::max() - delay) {
            setError(error, trackError(track, commandPosition,
                                       "MMD track time overflows"));
            return false;
        }
        if (delay != 0U) {
            if (position < header.end && bytes[position] == 0xfeU)
                result.fadeEndTick = tick;
            for (auto& gate : gates) {
                if (gate && result.events[gate->release].tick == tick) gate.reset();
            }
        }
        tick += delay;
    }

    if (!ended) {
        setError(error, trackError(track, position, "MMD track reached its boundary without FE"));
        return false;
    }
    result.finalTick = tick;
    // A replacement gate may move the last pending release earlier.
    // Recompute instead of retaining the old (now invalid) maximum.
    result.lastEventTick = tick;
    for (const auto& event : result.events) {
        result.lastEventTick = std::max(result.lastEventTick, event.tick);
    }
    return true;
}

bool safeLcm(std::uint64_t lhs, std::uint64_t rhs, std::uint64_t& result) {
    if (lhs == 0U || rhs == 0U) {
        result = 0U;
        return true;
    }
    const auto divisor = std::gcd(lhs, rhs);
    const auto reduced = lhs / divisor;
    if (reduced > kMaxLoopPeriodTicks / rhs) {
        return false;
    }
    result = reduced * rhs;
    return result <= kMaxLoopPeriodTicks;
}


struct TempoSegment {
    std::uint64_t tick{};
    long double frameStart{};
    long double framesPerTick{};
};

// NP2 mpu98ii.c makeintclock: tempo*2*relative/64 is integer,
// with a minimum of 10 (5 BPM). C2 selects 48 PPQN. This models
// NP2's tempo quantization, not the original oscillator cycle count.
long double mpuTempo(int base, unsigned relative) {
    const auto twiceBpm = std::max(10U, static_cast<unsigned>(base) * 2U * relative / 64U);
    return static_cast<long double>(twiceBpm) / 2.0L;
}

long double framesPerTickFor(int sampleRate, long double bpm) {
    return static_cast<long double>(sampleRate) * 60.0L /
           (bpm * 48.0L);
}

std::optional<std::uint64_t> frameAtTick(
    std::uint64_t tick, const std::vector<TempoSegment>& segments) {
    if (segments.empty()) {
        return std::nullopt;
    }
    auto segment = std::upper_bound(segments.begin(), segments.end(), tick,
        [](std::uint64_t value, const TempoSegment& candidate) {
            return value < candidate.tick;
        });
    if (segment == segments.begin()) return std::nullopt;
    --segment;
    const auto frames = segment->frameStart +
                        static_cast<long double>(tick - segment->tick) *
                            segment->framesPerTick;
    const auto rounded = std::floor(frames + 0.5L);
    if (!std::isfinite(rounded) || rounded < 0.0L ||
        rounded >= std::ldexp(1.0L, 64)) {
        return std::nullopt;
    }
    return static_cast<std::uint64_t>(rounded);
}

} // namespace

std::optional<MmdSong> parseMmdSong(std::span<const std::uint8_t> bytes,
                                    std::string* error) {
    if (bytes.size() < kHeaderSize) {
        setError(error, "MMD header is truncated");
        return std::nullopt;
    }
    if (bytes[0] == 0U) {
        setError(error, "MMD tempo is zero");
        return std::nullopt;
    }

    std::array<TrackHeader, kTrackCount> headers{};
    for (std::size_t track = 0; track < kTrackCount; ++track) {
        const auto headerOffset = 2U + track * 4U;
        const auto start = static_cast<std::size_t>(readLe16(bytes, headerOffset));
        headers[track] = TrackHeader{start, bytes.size(), bytes[headerOffset + 2U],
                                     bytes[headerOffset + 3U]};
    }

    UserSysexTable userSysex{};
    std::size_t sysexTableStart = bytes.size();
    if (headers[0].start >= 0x4cU && headers[0].start < bytes.size()) {
        const auto table = static_cast<std::size_t>(readLe16(bytes, 0x4aU));
        if (table != 0U) {
            if (table < 0x4cU || table > bytes.size() ||
                bytes.size() - table < kUserSysexCount * 2U) {
                setError(error, "MMD User SysEx pointer table is outside the resource");
                return std::nullopt;
            }
            sysexTableStart = table;
            const auto payloadStart = table + kUserSysexCount * 2U;
            std::array<std::size_t, kUserSysexCount> pointers{};
            for (std::size_t slot = 0; slot < kUserSysexCount; ++slot) {
                const auto pointer = static_cast<std::size_t>(
                    readLe16(bytes, table + slot * 2U));
                if (pointer == 0U || pointer == 0xffffU) continue;
                if (pointer < payloadStart || pointer >= bytes.size()) {
                    setError(error, "MMD User SysEx slot pointer is outside its payload area");
                    return std::nullopt;
                }
                pointers[slot] = pointer;
            }
            for (std::size_t slot = 0; slot < kUserSysexCount; ++slot) {
                const auto start = pointers[slot];
                if (!start) continue;
                auto end = bytes.size();
                for (const auto other : pointers) if (other > start) end = std::min(end, other);
                userSysex[slot] = UserSysexRange{start, end};
            }
        }
    }

    // Physical track data ends at the next track pointer or User SysEx table.
    // This prevents a malformed track from consuming another track's bytes.
    for (auto& header : headers) {
        if (header.start == 0U || header.channel >= 16U) continue;
        if (header.start < kHeaderSize || header.start >= sysexTableStart) {
            setError(error, "MMD active track pointer is outside the track data");
            return std::nullopt;
        }
        header.end = sysexTableStart;
        for (const auto& other : headers) {
            if (other.start > header.start) header.end = std::min(header.end, other.start);
        }
    }

    const auto globalTranspose = static_cast<int>(
        static_cast<std::int8_t>(bytes[1]));
    const auto initialTempo = static_cast<int>(bytes[0]);
    std::size_t activeTrackCount = 0U;
    std::uint64_t commonStart = 0U;
    std::uint64_t commonPeriod = 0U;
    std::optional<std::uint64_t> lastFiniteEvent;

    for (std::size_t track = 0; track < kTrackCount; ++track) {
        const auto& header = headers[track];
        if (header.start == 0U || header.channel >= 16U) {
            continue;
        }
        if (header.start >= bytes.size()) {
            setError(error, "MMD track pointer is outside the resource");
            return std::nullopt;
        }
        ++activeTrackCount;
        TrackParseOptions options;
        TrackParseResult discovery;
        if (!parseTrack(bytes, header, track, globalTranspose, userSysex,
                        options, discovery, error)) {
            return std::nullopt;
        }
        if (discovery.hasInfiniteLoop) {
            const auto period = discovery.loopEndTick -
                                discovery.loopStartTick;
            if (period == 0U || period > kMaxLoopPeriodTicks) {
                setError(error, "MMD infinite loop period is outside the supported range");
                return std::nullopt;
            }
            commonStart = std::max(commonStart,
                                   discovery.loopStartTick);
            std::uint64_t nextPeriod = period;
            if (commonPeriod != 0U &&
                !safeLcm(commonPeriod, period, nextPeriod)) {
                setError(error, "MMD tracks have an unsafe combined loop period");
                return std::nullopt;
            }
            commonPeriod = nextPeriod;
        } else if (!discovery.events.empty()) {
            lastFiniteEvent = std::max(lastFiniteEvent.value_or(0U), discovery.lastEventTick);
        }
    }

    if (activeTrackCount == 0U) {
        setError(error, "MMD has no active tracks");
        return std::nullopt;
    }

    std::uint64_t renderHorizon = 0U;
    std::uint64_t playbackLoopStart = 0U;
    std::uint64_t playbackLoopEnd = 0U;
    if (commonPeriod != 0U) {
        if (commonStart > kMaxRenderedLoopTicks ||
            commonPeriod > (kMaxRenderedLoopTicks - commonStart) / 2U) {
            setError(error, "MMD combined loop exceeds the render limit");
            return std::nullopt;
        }
        playbackLoopStart = commonStart + commonPeriod;
        if (lastFiniteEvent && *lastFiniteEvent >= playbackLoopStart) {
            if (*lastFiniteEvent >= kMaxRenderedLoopTicks - commonPeriod) {
                setError(error, "MMD one-shot track exceeds the loop horizon limit");
                return std::nullopt;
            }
            playbackLoopStart = *lastFiniteEvent + 1U;
        }
        playbackLoopEnd = playbackLoopStart + commonPeriod;
        renderHorizon = playbackLoopEnd;
    }

    MmdSong song;
    song.tempoBpm = initialTempo;
    song.activeTracks = activeTrackCount;
    song.loopStartTick = playbackLoopStart;
    song.loopEndTick = playbackLoopEnd;

    for (std::size_t track = 0; track < kTrackCount; ++track) {
        const auto& header = headers[track];
        if (header.start == 0U || header.channel >= 16U) {
            continue;
        }
        TrackParseOptions options;
        if (commonPeriod != 0U) {
            options.infiniteLoopHorizon = renderHorizon;
        }
        TrackParseResult parsed;
        if (!parseTrack(bytes, header, track, globalTranspose, userSysex,
                        options, parsed, error)) {
            return std::nullopt;
        }
        if (commonPeriod != 0U && !parsed.hasInfiniteLoop) {
            for (const auto& event : parsed.events) {
                if (event.tick >= playbackLoopStart) {
                    setError(error, trackError(
                        track, header.start,
                        "one-shot track continues into the repeating MMD loop"));
                    return std::nullopt;
                }
            }
        }
        if (commonPeriod != 0U && parsed.hasInfiniteLoop) {
            // The rendered cycle is half-open. Boundary note-offs are already
            // represented at the equivalent phase at the start of the warm cycle.
            std::erase_if(parsed.events, [renderHorizon](const MmdEvent& event) {
                return event.tick >= renderHorizon;
            });
        }
        song.fadeTracks[track] = {header.channel, parsed.fadeEndTick.value_or(parsed.finalTick), parsed.hasInfiniteLoop};
        song.lengthTicks = std::max(song.lengthTicks, parsed.lastEventTick);
        if (parsed.events.size() > kMaxSongEvents - song.events.size()) {
            setError(error, "MMD event limit reached");
            return std::nullopt;
        }
        song.events.insert(song.events.end(),
                           std::make_move_iterator(parsed.events.begin()),
                           std::make_move_iterator(parsed.events.end()));
    }

    if (commonPeriod != 0U) {
        song.lengthTicks = playbackLoopEnd;
    }
    std::stable_sort(song.events.begin(), song.events.end(),
                     [](const MmdEvent& lhs, const MmdEvent& rhs) {
                         if (lhs.tick != rhs.tick) {
                             return lhs.tick < rhs.tick;
                         }
                         if (lhs.track != rhs.track) {
                             return lhs.track < rhs.track;
                         }
                         if (lhs.releaseAfterCommands != rhs.releaseAfterCommands) {
                             return !lhs.releaseAfterCommands;
                         }
                         return lhs.order < rhs.order;
                     });
    return song;
}

std::optional<MmdRenderTimeline> buildMmdRenderTimeline(
    const MmdSong& song, int sampleRate, std::uint32_t maxDurationSeconds,
    std::string* error) {
    if (sampleRate < 8000 || sampleRate > 192000) {
        setError(error, "MMD render timeline received an unsupported sample rate");
        return std::nullopt;
    }
    if (song.tempoBpm <= 0 || maxDurationSeconds == 0U) {
        setError(error, "MMD render timeline received invalid tempo or duration limits");
        return std::nullopt;
    }

    std::vector<TempoSegment> tempoSegments;
    tempoSegments.push_back(
        TempoSegment{0U, 0.0L, framesPerTickFor(sampleRate, mpuTempo(song.tempoBpm, 64U))});
    auto tempoTick = std::uint64_t{0U};
    auto elapsedFrames = 0.0L;
    auto currentBpm = mpuTempo(song.tempoBpm, 64U);
    for (const auto& event : song.events) {
        if (event.kind != MmdEventKind::Tempo) {
            continue;
        }
        if (event.tempoInterpolation != 0U || event.tempoMultiplier == 0U) {
            setError(error, "MMD tempo interpolation or zero multiplier is unsupported");
            return std::nullopt;
        }
        if (event.tick < tempoTick) {
            setError(error, "MMD tempo events are not ordered by time");
            return std::nullopt;
        }
        elapsedFrames += static_cast<long double>(event.tick - tempoTick) *
                         framesPerTickFor(sampleRate, currentBpm);
        tempoTick = event.tick;
        currentBpm = mpuTempo(song.tempoBpm, event.tempoMultiplier);
        const TempoSegment replacement{
            tempoTick, elapsedFrames, framesPerTickFor(sampleRate, currentBpm)};
        if (tempoSegments.back().tick == tempoTick) {
            tempoSegments.back() = replacement;
        } else {
            tempoSegments.push_back(replacement);
        }
    }

    MmdRenderTimeline timeline;
    timeline.eventFrames.reserve(song.events.size());
    for (const auto& event : song.events) {
        const auto frame = frameAtTick(event.tick, tempoSegments);
        if (!frame) {
            setError(error, "MMD event time exceeds the render frame range");
            return std::nullopt;
        }
        if (!timeline.eventFrames.empty() && *frame < timeline.eventFrames.back()) {
            setError(error, "MMD events are not ordered by time");
            return std::nullopt;
        }
        timeline.eventFrames.push_back(*frame);
    }

    const auto maxFrames = static_cast<std::uint64_t>(sampleRate) *
                           static_cast<std::uint64_t>(maxDurationSeconds);
    if (song.loops()) {
        const auto start = frameAtTick(song.loopStartTick, tempoSegments);
        const auto end = frameAtTick(song.loopEndTick, tempoSegments);
        if (!start || !end || *end <= *start) {
            setError(error, "MMD loop has an invalid render-frame range");
            return std::nullopt;
        }
        timeline.loopStartFrame = *start;
        timeline.loopEndFrame = *end;
        timeline.totalFrames = *end;
    } else {
        const auto end = frameAtTick(song.lengthTicks, tempoSegments);
        if (!end || *end > std::numeric_limits<std::uint64_t>::max() -
                              static_cast<std::uint64_t>(sampleRate) / 2U) {
            setError(error, "MMD sequence end exceeds the render frame range");
            return std::nullopt;
        }
        timeline.totalFrames = *end + static_cast<std::uint64_t>(sampleRate) / 2U;
    }
    if (timeline.totalFrames == 0U || timeline.totalFrames > maxFrames) {
        setError(error, "MMD PCM duration exceeds the configured render limit");
        return std::nullopt;
    }
    for (const auto frame : timeline.eventFrames) {
        if (frame > timeline.totalFrames) {
            setError(error, "MMD event occurs after its rendered sequence");
            return std::nullopt;
        }
    }
    // A bounded 32-bit frame index per music tick (no PCM allocation).
    // Bound both frame representation and allocation for malformed inputs.
    if (song.lengthTicks > kMaxRenderedLoopTicks ||
        timeline.totalFrames > std::numeric_limits<std::uint32_t>::max()) {
        setError(error, "MMD musical clock exceeds bounded timeline");
        return std::nullopt;
    }
    timeline.tickFrames.reserve(static_cast<std::size_t>(song.lengthTicks + 1U));
    for (std::uint64_t tick = 0; tick <= song.lengthTicks; ++tick) {
        auto at = frameAtTick(tick, tempoSegments);
        if (!at || *at > timeline.totalFrames) {
            setError(error, "MMD invalid musical clock boundary");
            return std::nullopt;
        }
        timeline.tickFrames.push_back(static_cast<std::uint32_t>(*at));
    }
    return timeline;
}

MmdPlaybackCursor::MmdPlaybackCursor(MmdSong song, MmdRenderTimeline timeline, unsigned phase)
    : song_(std::move(song)), timeline_(std::move(timeline)), tickPhase_(phase & 7U) {
    rawVolume_.fill(127U);
    for (std::size_t i = 0; i < trackChannel_.size(); ++i)
        trackChannel_[i] = song_.fadeTracks[i].channel;
    loopEventIndex_ = static_cast<std::size_t>(std::lower_bound(
        timeline_.eventFrames.begin(), timeline_.eventFrames.end(),
        timeline_.loopStartFrame) - timeline_.eventFrames.begin());
}

void MmdPlaybackCursor::beginFade(unsigned elapsedHostTicks) {
    fading_ = true;
    // Restore has only the game's 60 Hz remaining timer, not the MPU clock
    // or the original song cursor. Estimate the lost attenuation explicitly.
    if (elapsedHostTicks && !fadeAttenuation_) {
        const auto estimatedTicks = static_cast<std::uint64_t>(elapsedHostTicks) *
            static_cast<unsigned>(std::max(0, song_.tempoBpm)) * 48U / 3600U;
        fadeAttenuation_ = static_cast<unsigned>(std::min<std::uint64_t>(126U, (estimatedTicks / 8U) * 3U));
        fadeRefresh_ = true;
    }
}

bool MmdPlaybackCursor::emitFadeVolumes(std::uint64_t tick, const Dispatch& dispatch, std::string& error) {
    // PC-98 MMD.COM 04ef-052a: raw per-track CC7, saturating subtract.
    for (std::size_t i = 0; i < trackChannel_.size(); ++i) {
        const auto& track = song_.fadeTracks[i];
        if (trackChannel_[i] >= 16U || (!track.looping && tick >= track.endTick)) continue;
        MmdEvent e;
        e.track = static_cast<std::uint8_t>(i);
        e.tick = tick;
        e.status = static_cast<std::uint8_t>(0xb0U | trackChannel_[i]);
        e.data1 = 7U;
        e.data2 = static_cast<std::uint8_t>(rawVolume_[i] > fadeAttenuation_ ? rawVolume_[i] - fadeAttenuation_ : 0U);
        if (!dispatch(e, error)) return false;
    }
    return true;
}

bool MmdPlaybackCursor::render(std::span<std::int16_t> stereo,
                               std::size_t& produced, const Dispatch& dispatch,
                               const Write& write, std::string& error) {
    produced = 0U;
    if ((stereo.size() & 1U) != 0U ||
        timeline_.eventFrames.size() != song_.events.size()) {
        error = "MMD playback cursor received invalid stereo or timeline data";
        return false;
    }
    const bool looping = timeline_.loopEndFrame > timeline_.loopStartFrame;
    const auto end = looping ? timeline_.loopEndFrame : timeline_.totalFrames;
    const auto requested = stereo.size() / 2U;
    while (produced < requested && !fadeFinished_) {
        if (frame_ >= end) {
            if (!looping) break;
            frame_ = timeline_.loopStartFrame;
            eventIndex_ = loopEventIndex_;
            tickIndex_ = static_cast<std::size_t>(song_.loopStartTick);
        }
        while (eventIndex_ < song_.events.size() &&
               timeline_.eventFrames[eventIndex_] <= frame_) {
            const auto& event = song_.events[eventIndex_];
            if (event.kind == MmdEventKind::ChannelChange) {
                if (event.track < trackChannel_.size()) trackChannel_[event.track] = event.data1;
                ++eventIndex_;
                continue; // internal driver state, not a MIDI message
            }
            const MmdEvent* effective = &event;
            MmdEvent adjusted;
            if (event.kind == MmdEventKind::Midi && event.track < rawVolume_.size()) {
                trackChannel_[event.track] = event.status & 0x0fU;
                if ((event.status & 0xf0U) == 0xb0U && event.data1 == 7U) {
                    rawVolume_[event.track] = event.data2;
                    adjusted = event;
                    adjusted.data2 = static_cast<std::uint8_t>(event.data2 > fadeAttenuation_ ? event.data2 - fadeAttenuation_ : 0U);
                    effective = &adjusted;
                }
            }
            if (!dispatch(*effective, error)) return false;
            if (event.kind == MmdEventKind::Midi && event.data1 < 128U) {
                const auto command = event.status & 0xf0U;
                auto& notes = activeNotes_[event.status & 0x0fU];
                if (command == 0x90U) notes.set(event.data1, event.data2 != 0U);
                else if (command == 0x80U) notes.reset(event.data1);
            }
            ++eventIndex_;
        }
        // The resident processes track commands first, then increments fade
        // on every eighth music tick. Loop rewind does not reset the phase.
        while (tickIndex_ < timeline_.tickFrames.size() &&
               timeline_.tickFrames[tickIndex_] <= frame_) {
            const auto tick = tickIndex_++;
            tickPhase_ = (tickPhase_ + 1U) & 7U;
            if (fading_ && tickPhase_ == 0U) {
                fadeAttenuation_ += 3U;
                if (fadeAttenuation_ >= 128U) { fadeFinished_ = true; break; }
                fadeRefresh_ = true;
            }
            if (fading_ && fadeRefresh_) {
                if (!emitFadeVolumes(tick, dispatch, error)) return false;
                fadeRefresh_ = false;
            }
        }
        if (fadeFinished_) break;
        auto next = end;
        if (tickIndex_ < timeline_.tickFrames.size())
            next = std::min<std::uint64_t>(next, timeline_.tickFrames[tickIndex_]);
        if (eventIndex_ < timeline_.eventFrames.size()) {
            next = std::min(next, timeline_.eventFrames[eventIndex_]);
        }
        const auto count = static_cast<std::size_t>(std::min<std::uint64_t>(
            std::min<std::uint64_t>(requested - produced, 8192U), next - frame_));
        if (count == 0U) {
            error = "MMD playback cursor failed to advance";
            return false;
        }
        if (!write(stereo.subspan(produced * 2U, count * 2U), error)) return false;
        frame_ += count;
        produced += count;
    }
    return true;
}

bool MmdPlaybackCursor::resetChannelControllers(const Dispatch& dispatch, std::string& error) {
    // MMD 2.2g 024a -> c76 / 02ca -> ba7, bd1-c46. Every mstart
    // reinitializes MPU transport and emits these five short messages.
    for (unsigned ch = 0; ch < 16U; ++ch) {
        for (const auto& bytes : std::array<std::array<std::uint8_t, 3>, 5>{{
            {0xe0U, 0U, 64U}, {0xb0U, 64U, 0U}, {0xb0U, 1U, 0U},
            {0xb0U, 7U, 127U}, {0xb0U, 10U, 64U}}}) {
            MmdEvent event;
            event.status = static_cast<std::uint8_t>(bytes[0] | ch);
            event.data1 = bytes[1]; event.data2 = bytes[2];
            if (!dispatch(event, error)) return false;
        }
    }
    return true;
}

bool MmdPlaybackCursor::releaseNotes(const Dispatch& dispatch, std::string& error) {
    // Retail PM2 has unique active MIDI channels per track; a channel/pitch
    // ledger suffices. Unlike the old CC120/123 sweep, do not kill unrelated
    // release tails or alter persistent controller state. The DOS/V MMD.COM
    // STOP routine releases each occupied gate with 9n, pitch, velocity 0.
    for (std::size_t channel = 0; channel < activeNotes_.size(); ++channel) {
        auto& notes = activeNotes_[channel];
        for (std::size_t pitch = 0; pitch < notes.size(); ++pitch) {
            if (!notes.test(pitch)) continue;
            MmdEvent event;
            event.status = static_cast<std::uint8_t>(0x90U | channel);
            event.data1 = static_cast<std::uint8_t>(pitch);
            if (!dispatch(event, error)) return false;
            notes.reset(pitch);
        }
    }
    return true;
}

} // namespace pm2
