#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string_view>

namespace lwkit {

enum class EventKind : std::uint8_t {
    ready = 1, failed, notice, txStarted, txFinished, txAborted, txFailed, captureGain, captureGainError,
    recordingFailed, replayFinished
};

inline constexpr std::size_t eventHeaderBytes = 13;
inline constexpr std::size_t maxEventBytes = 1024;

struct ModuleEvent {
    EventKind kind;
    std::uint32_t session;
    std::uint32_t value = 0;
    std::string_view text{};
};

inline constexpr std::array<std::uint8_t, 4> eventMagic{'K', 'M', 'E', '1'};

inline void putEventWord(std::uint8_t* bytes, std::uint32_t value)
{
    for (int i = 0; i < 4; ++i) {
        bytes[i] = static_cast<std::uint8_t>(value >> (8 * i));
    }
}

inline std::uint32_t getEventWord(const std::uint8_t* bytes)
{
    return std::uint32_t(bytes[0]) | (std::uint32_t(bytes[1]) << 8) |
           (std::uint32_t(bytes[2]) << 16) | (std::uint32_t(bytes[3]) << 24);
}

inline int encodeEvent(ModuleEvent event, std::array<std::uint8_t, maxEventBytes>& packet)
{
    std::copy(eventMagic.begin(), eventMagic.end(), packet.begin());
    packet[4] = static_cast<std::uint8_t>(event.kind);
    putEventWord(packet.data() + 5, event.session);
    putEventWord(packet.data() + 9, event.value);
    const auto length = std::min(event.text.size(), packet.size() - eventHeaderBytes);
    if (length) {
        std::memcpy(packet.data() + eventHeaderBytes, event.text.data(), length);
    }
    return static_cast<int>(eventHeaderBytes + length);
}

// The text view is valid while the datagram buffer is alive.
inline bool decodeEvent(const void* data, std::size_t count, ModuleEvent& event)
{
    if (!data || count < eventHeaderBytes || count > maxEventBytes) {
        return false;
    }
    const auto* bytes = static_cast<const std::uint8_t*>(data);
    if (!std::equal(eventMagic.begin(), eventMagic.end(), bytes) || bytes[4] == 0 ||
        bytes[4] > static_cast<std::uint8_t>(EventKind::replayFinished)) {
        return false;
    }
    event = {static_cast<EventKind>(bytes[4]), getEventWord(bytes + 5), getEventWord(bytes + 9),
             {reinterpret_cast<const char*>(bytes + eventHeaderBytes), count - eventHeaderBytes}};
    return true;
}

template<class Socket>
void sendEvent(const Socket& socket, ModuleEvent event)
{
    std::array<std::uint8_t, maxEventBytes> packet;
    const auto size = encodeEvent(event, packet);
    socket.send(packet.data(), size);
}

} // namespace lwkit
