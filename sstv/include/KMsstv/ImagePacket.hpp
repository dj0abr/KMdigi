#pragma once

#include <KMsstv/SstvProtocol.hpp>

#include <algorithm>
#include <array>
#include <cstddef>

namespace kmsstv {

enum class ImageMessageType : std::uint8_t { begin = 1, line = 2, end = 3 };

inline constexpr std::size_t imageHeaderBytes = 20;
inline constexpr std::size_t imageLineBytes = imageWidth * 3;
inline constexpr std::size_t maxImageDatagramBytes = imageHeaderBytes + imageLineBytes;

struct ImageMessage {
    ImageMessageType type{};
    Mode mode{};
    std::uint64_t imageId = 0;
    std::uint16_t row = 0;
    bool partial = false;
    bool synchronized = false;
    bool complete = false;
    std::array<std::uint8_t, imageLineBytes> rgb{};
};

namespace image_wire {

inline constexpr std::array<std::uint8_t, 4> magic{'K', 'S', 'S', 'T'};
inline constexpr std::uint8_t version = 1;
inline constexpr std::uint8_t partialFlag = 0x01;
inline constexpr std::uint8_t synchronizedFlag = 0x02;
inline constexpr std::uint8_t completeFlag = 0x04;

inline bool validMode(Mode mode)
{
    switch (mode) {
    case Mode::martin1:
    case Mode::martin2:
    case Mode::scottie1:
    case Mode::scottie2:
        return true;
    }
    return false;
}

} // namespace image_wire

// Validates a version-1 KSST datagram locally.
inline bool decodeImagePacket(const void* data, std::size_t size, ImageMessage& message) noexcept
{
    using namespace image_wire;
    if (!data || size < imageHeaderBytes) {
        return false;
    }
    const auto* bytes = static_cast<const std::uint8_t*>(data);
    if (!std::equal(magic.begin(), magic.end(), bytes) || bytes[4] != version ||
        bytes[18] != 0 || bytes[19] != 0) {
        return false;
    }

    const auto type = static_cast<ImageMessageType>(bytes[5]);
    const auto mode = static_cast<Mode>(bytes[6]);
    const auto flags = bytes[7];
    const auto row = static_cast<std::uint16_t>(bytes[16] | (bytes[17] << 8));
    if (!validMode(mode)) {
        return false;
    }
    switch (type) {
    case ImageMessageType::begin:
        if (size != imageHeaderBytes || row != 0 || (flags & ~partialFlag)) {
            return false;
        }
        break;
    case ImageMessageType::line:
        if (size != maxImageDatagramBytes || row >= imageHeight ||
            (flags & ~(partialFlag | synchronizedFlag))) {
            return false;
        }
        break;
    case ImageMessageType::end:
        if (size != imageHeaderBytes || row != 0 || (flags & ~(partialFlag | completeFlag)) ||
            flags == (partialFlag | completeFlag)) {
            return false;
        }
        break;
    default:
        return false;
    }

    std::uint64_t imageId = 0;
    for (unsigned byte = 0; byte < 8; ++byte) {
        imageId |= std::uint64_t(bytes[8 + byte]) << (8 * byte);
    }
    if (!imageId) {
        return false;
    }
    message = {type, mode, imageId, row, bool(flags & partialFlag),
               bool(flags & synchronizedFlag), bool(flags & completeFlag), {}};
    if (type == ImageMessageType::line) {
        std::copy_n(bytes + imageHeaderBytes, imageLineBytes, message.rgb.begin());
    }
    return true;
}

} // namespace kmsstv
