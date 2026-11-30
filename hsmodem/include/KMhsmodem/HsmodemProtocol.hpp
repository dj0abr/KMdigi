#pragma once

#include <cstddef>
#include <cstdint>
#include <string_view>

namespace kmhsmodem {

enum class Mode : std::uint8_t { apsk8 = 8, qpsk4410 = 4 };

namespace wire {

inline constexpr int controlPort = 47'132;
inline constexpr int guiPort = 47'133;
inline constexpr int sampleRate = 12'000;
inline constexpr int defaultCapturePort = 47'120;
inline constexpr int defaultPlaybackPort = 47'121;
inline constexpr char controlPrefix[] = "KMH1 ";
inline constexpr int maxCommandBytes = 65'507;

inline constexpr char constellationMagic[] = "HSIQ";
inline constexpr std::size_t constellationHeaderBytes = 10;
inline constexpr std::size_t constellationPointBytes = 4;
inline constexpr std::size_t maxConstellationPoints = 96;
inline constexpr int constellationScale = 4096;
inline constexpr std::size_t maxTxJpegBytes = 200'000;
inline constexpr std::size_t imageBlockBytes = 219;
inline constexpr std::size_t firstImageBlockBytes = imageBlockBytes - 55;
inline constexpr std::size_t maxImageBlocks = 1024;
inline constexpr std::size_t maxRxJpegBytes = maxImageBlocks * imageBlockBytes - 55;

constexpr std::size_t imageBlockOffset(std::size_t block)
{
    return block == 0 ? 0 : block * imageBlockBytes - 55;
}

constexpr std::size_t imageBlockIndex(std::size_t offset)
{
    return offset == 0 ? 0 : (offset + 55) / imageBlockBytes;
}

constexpr std::size_t imageBlockCount(std::size_t jpegBytes)
{
    return (jpegBytes + 55 + imageBlockBytes - 1) / imageBlockBytes;
}

constexpr std::size_t imageBlockCapacity(std::size_t block)
{
    return block == 0 ? firstImageBlockBytes : imageBlockBytes;
}

} // namespace wire
struct ConstellationPacket {
    std::uint32_t session;
    Mode mode;
    bool locked;
    std::string_view points;
};

// Point bytes view the datagram and are valid for its lifetime.
inline bool decodeConstellationPacket(const void* data, std::size_t size, ConstellationPacket& packet)
{
    using namespace wire;
    if (!data || size < constellationHeaderBytes) {
        return false;
    }
    const auto* bytes = static_cast<const char*>(data);
    const auto pointBytes = size - constellationHeaderBytes;
    const auto mode = static_cast<Mode>(bytes[8]);
    if (std::string_view(bytes, 4) != constellationMagic ||
        (mode != Mode::apsk8 && mode != Mode::qpsk4410) ||
        (bytes[9] != 0 && bytes[9] != 1) ||
        pointBytes % constellationPointBytes ||
        pointBytes / constellationPointBytes > maxConstellationPoints) {
        return false;
    }
    const auto* u = reinterpret_cast<const std::uint8_t*>(bytes);
    const auto session = std::uint32_t(u[4]) | (std::uint32_t(u[5]) << 8) |
                         (std::uint32_t(u[6]) << 16) | (std::uint32_t(u[7]) << 24);
    packet = {session, mode, bytes[9] == 1, {bytes + constellationHeaderBytes, pointBytes}};
    return true;
}

} // namespace kmhsmodem
