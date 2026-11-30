#pragma once

#include <KMhsmodem/HsmodemProtocol.hpp>

#include <algorithm>
#include <array>
#include <string_view>

namespace kmhsmodem {

enum class ImageMessageType : std::uint8_t { begin = 1, data = 2, end = 3, block = 4 };

inline constexpr std::size_t imageHeaderBytes = 24;
inline constexpr std::size_t imageChunkBytes = 1200;
inline constexpr std::size_t maxImageDatagramBytes = imageHeaderBytes + imageChunkBytes;

struct ImageMessage {
    ImageMessageType type{};
    Mode mode{};
    bool matchesFileId = false;
    std::uint32_t session = 0;
    std::uint32_t imageId = 0;
    std::uint32_t jpegBytes = 0;
    std::uint32_t offset = 0;
    // ASCII filename for Begin, JPEG bytes for Data, empty for End.
    std::string_view payload;
    bool blockStream = false;
    bool complete = false;
};

namespace image_wire {

inline constexpr std::array<std::uint8_t, 4> signature{'H', 'S', 'M', '1'};
inline constexpr std::uint8_t matchesFileId = 1;
inline constexpr std::uint8_t blockStream = 2;
inline constexpr std::uint8_t complete = 4;
inline constexpr std::size_t maxFilenameBytes = 50;

inline std::uint32_t word(const std::uint8_t* data) noexcept
{
    return std::uint32_t(data[0]) | (std::uint32_t(data[1]) << 8) |
           (std::uint32_t(data[2]) << 16) | (std::uint32_t(data[3]) << 24);
}

} // namespace image_wire

// The payload view is valid while the datagram buffer is alive.
inline bool decodeImagePacket(const void* data, std::size_t size, ImageMessage& result) noexcept
{
    using namespace image_wire;
    const auto* bytes = static_cast<const std::uint8_t*>(data);
    if (!bytes || size < imageHeaderBytes || size > maxImageDatagramBytes ||
        !std::equal(signature.begin(), signature.end(), bytes) || bytes[6] > (matchesFileId | blockStream | complete) ||
        bytes[7] != 0) {
        return false;
    }

    const auto type = static_cast<ImageMessageType>(bytes[4]);
    const auto mode = static_cast<Mode>(bytes[5]);
    const auto flags = bytes[6];
    const bool streamed = (flags & blockStream) != 0;
    if ((!streamed && (flags & complete)) ||
        (streamed && type != ImageMessageType::end && flags != blockStream) ||
        (streamed && (flags & matchesFileId) && !(flags & complete))) {
        return false;
    }
    const auto session = word(bytes + 8);
    const auto id = word(bytes + 12);
    const auto total = word(bytes + 16);
    const auto offset = word(bytes + 20);
    const std::string_view payload(reinterpret_cast<const char*>(bytes + imageHeaderBytes),
                                   size - imageHeaderBytes);
    if ((mode != Mode::apsk8 && mode != Mode::qpsk4410) ||
        !session || !id || total < 5 || total > wire::maxRxJpegBytes || offset > total) {
        return false;
    }
    switch (type) {
    case ImageMessageType::begin:
        if (offset != 0 || payload.size() <= 4 || payload.size() > maxFilenameBytes ||
            payload.substr(payload.size() - 4) != ".jpg" ||
            !std::all_of(payload.begin(), payload.end() - 4, [](unsigned char c) {
                return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                       (c >= '0' && c <= '9') || c == '-' || c == '_';
            })) {
            return false;
        }
        break;
    case ImageMessageType::data:
        if (streamed || offset % imageChunkBytes != 0 || offset == total ||
            payload.size() != std::min<std::size_t>(imageChunkBytes, total - offset)) {
            return false;
        }
        break;
    case ImageMessageType::block: {
        const auto index = wire::imageBlockIndex(offset);
        if (!streamed || offset == total || offset != wire::imageBlockOffset(index) ||
            payload.size() != std::min<std::size_t>(wire::imageBlockCapacity(index), total - offset)) {
            return false;
        }
        break;
    }
    case ImageMessageType::end:
        if (offset != total || !payload.empty()) {
            return false;
        }
        break;
    default:
        return false;
    }

    result = {type, mode, (flags & matchesFileId) != 0, session, id, total, offset, payload,
              streamed, type == ImageMessageType::end && (!streamed || (flags & complete))};
    return true;
}

} // namespace kmhsmodem
