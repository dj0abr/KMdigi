#pragma once

#include <KMkgstv/KgstvProtocol.hpp>

#include <algorithm>
#include <array>
#include <cstddef>

namespace kmkgstv {

enum class ImageMessageType : std::uint8_t { begin = 1, tile = 2, end = 3 };

inline constexpr std::size_t imageHeaderBytes = 16;
inline constexpr std::size_t imageTileBytes = tileSize * tileSize * 3;
inline constexpr std::size_t maxImageDatagramBytes = imageHeaderBytes + imageTileBytes;

struct ImageMessage {
    ImageMessageType type{};
    Mode mode{};
    std::uint32_t imageId = 0;
    std::uint8_t x = 0; // tile column, not pixel position
    std::uint8_t y = 0; // tile row, not pixel position
    std::uint16_t receivedTiles = 0;
    bool convolution = false;
    bool aborted = false;
    bool interrupted = false;
    bool repair = false;
    std::array<std::uint8_t, imageTileBytes> rgb{};

    bool complete() const noexcept { return receivedTiles == tileCount; }
};

namespace image_wire {

inline constexpr std::array<std::uint8_t, 5> signature{'K', 'G', 'S', 'T', 1};
inline constexpr unsigned convolutionFlag = 0x01;
inline constexpr unsigned abortedFlag = 0x02;
inline constexpr unsigned interruptedFlag = 0x04;
inline constexpr unsigned repairFlag = 0x08;

} // namespace image_wire

// Validates a version-1 KGST datagram locally.
inline bool decodeImagePacket(const void* data, std::size_t size, ImageMessage& result) noexcept
{
    using namespace image_wire;
    const auto* bytes = static_cast<const std::uint8_t*>(data);
    if (!bytes || size < imageHeaderBytes ||
        !std::equal(signature.begin(), signature.end(), bytes)) {
        return false;
    }

    const auto type = static_cast<ImageMessageType>(bytes[5]);
    const auto mode = static_cast<Mode>(bytes[6]);
    const auto flags = bytes[7];
    const auto id = (std::uint32_t{bytes[8]} << 24) | (std::uint32_t{bytes[9]} << 16) |
                    (std::uint32_t{bytes[10]} << 8) | bytes[11];
    const auto count = static_cast<std::uint16_t>((bytes[14] << 8) | bytes[15]);
    if (id == 0 || count > tileCount || (mode != Mode::msk && mode != Mode::fsk4) ||
        flags > (convolutionFlag | abortedFlag | interruptedFlag | repairFlag)) {
        return false;
    }
    switch (type) {
    case ImageMessageType::begin:
        if (size != imageHeaderBytes || count != 0 || bytes[12] != 0 || bytes[13] != 0 ||
            (flags & ~convolutionFlag) != 0) {
            return false;
        }
        break;
    case ImageMessageType::tile:
        if (size != maxImageDatagramBytes || count == 0 ||
            bytes[12] >= tileColumns || bytes[13] >= tileRows ||
            (flags & (abortedFlag | interruptedFlag)) != 0) {
            return false;
        }
        break;
    case ImageMessageType::end:
        if (size != imageHeaderBytes || bytes[12] != 0 || bytes[13] != 0 ||
            (flags & repairFlag) != 0 || (flags & (abortedFlag | interruptedFlag)) ==
                (abortedFlag | interruptedFlag)) {
            return false;
        }
        break;
    default:
        return false;
    }

    result = {};
    result.type = type;
    result.mode = mode;
    result.imageId = id;
    result.x = bytes[12];
    result.y = bytes[13];
    result.receivedTiles = count;
    result.convolution = (flags & convolutionFlag) != 0;
    result.aborted = (flags & abortedFlag) != 0;
    result.interrupted = (flags & interruptedFlag) != 0;
    result.repair = (flags & repairFlag) != 0;
    if (type == ImageMessageType::tile) {
        std::copy_n(bytes + imageHeaderBytes, imageTileBytes, result.rgb.begin());
    }
    return true;
}

} // namespace kmkgstv
