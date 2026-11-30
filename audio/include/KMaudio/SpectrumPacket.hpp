#pragma once

#include <KMaudio/AudioProtocol.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <utility>
#include <vector>

namespace kmaudio {

inline constexpr int spectrumBins = 2049;
inline constexpr int narrowbandWaterfallBins = 4097;
inline constexpr int spectrumFrameMilliseconds = 80;
inline constexpr int waterfallTextFrameMilliseconds = 20;
inline constexpr std::size_t maxSpectrumDatagramBytes =
    12 + 4 * (spectrumBins + narrowbandWaterfallBins);

constexpr int spectrumFramePeriod(SpectrumResolution resolution)
{
    return resolution == SpectrumResolution::waterfallText ?
        waterfallTextFrameMilliseconds : spectrumFrameMilliseconds;
}

constexpr int waterfallBins(SpectrumResolution resolution)
{
    return resolution == SpectrumResolution::narrowband ? narrowbandWaterfallBins : spectrumBins;
}

constexpr double binWidthHz(int bins)
{
    return double(wire::sampleRate) / (2 * (bins - 1));
}

struct SpectrumFrame {
    std::uint32_t generation = 0;
    SpectrumResolution resolution = SpectrumResolution::standard;
    std::vector<float> spectrum;
    // Standard reuses spectrum. Narrowband has a separate row once its window fills.
    std::vector<float> waterfall;
};

namespace spectrum_wire {

inline constexpr std::array<std::uint8_t, 5> prefix{'K', 'M', 'S', 'P', 1};
inline constexpr std::size_t headerBytes = 12;
inline constexpr std::size_t spectrumBytes = spectrumBins * sizeof(float);
inline constexpr std::size_t waterfallBytes = narrowbandWaterfallBins * sizeof(float);
static_assert(sizeof(float) == 4 && std::numeric_limits<float>::is_iec559);
static_assert(headerBytes + spectrumBytes + waterfallBytes == maxSpectrumDatagramBytes);

inline std::uint32_t readUint32(const std::uint8_t* bytes)
{
    return std::uint32_t(bytes[0]) | (std::uint32_t(bytes[1]) << 8) |
           (std::uint32_t(bytes[2]) << 16) | (std::uint32_t(bytes[3]) << 24);
}

inline bool readLevels(const std::uint8_t* bytes, std::vector<float>& levels, std::size_t count)
{
    levels.resize(count);
    for (auto& level : levels) {
        const auto bits = readUint32(bytes);
        std::memcpy(&level, &bits, sizeof(level));
        if (!std::isfinite(level)) {
            return false;
        }
        bytes += sizeof(bits);
    }
    return true;
}

} // namespace spectrum_wire

// Decodes a complete KMSP datagram locally. Invalid input leaves frame unchanged.
inline bool decodeSpectrumPacket(const void* data, std::size_t size, SpectrumFrame& frame)
{
    using namespace spectrum_wire;
    if (!data || (size != headerBytes + spectrumBytes && size != maxSpectrumDatagramBytes)) {
        return false;
    }
    const auto* bytes = static_cast<const std::uint8_t*>(data);
    const bool hasWaterfall = size == maxSpectrumDatagramBytes;
    const auto resolution = static_cast<SpectrumResolution>(bytes[5]);
    if (!std::equal(prefix.begin(), prefix.end(), bytes) ||
        resolution > SpectrumResolution::waterfallText || bytes[6] || bytes[7] ||
        (hasWaterfall && resolution != SpectrumResolution::narrowband)) {
        return false;
    }

    SpectrumFrame decoded;
    decoded.generation = readUint32(bytes + 8);
    decoded.resolution = resolution;
    if (!readLevels(bytes + headerBytes, decoded.spectrum, spectrumBins) ||
        (hasWaterfall && !readLevels(bytes + headerBytes + spectrumBytes, decoded.waterfall,
                                     narrowbandWaterfallBins))) {
        return false;
    }
    frame = std::move(decoded);
    return true;
}

} // namespace kmaudio
