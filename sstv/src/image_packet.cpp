#include "image_packet.hpp"

namespace kmsstv {

bool decodeImageDatagram(const void* data, std::size_t size, ImageMessage& message) noexcept
{
    return decodeImagePacket(data, size, message);
}

std::size_t detail::encodeImageDatagram(const ImageMessage& message,
                                       std::array<std::uint8_t, maxImageDatagramBytes>& packet)
{
    using namespace image_wire;
    std::copy(magic.begin(), magic.end(), packet.begin());
    packet[4] = version;
    packet[5] = static_cast<std::uint8_t>(message.type);
    packet[6] = static_cast<std::uint8_t>(message.mode);
    packet[7] = (message.partial ? partialFlag : 0) |
                (message.synchronized ? synchronizedFlag : 0) |
                (message.complete ? completeFlag : 0);
    for (unsigned byte = 0; byte < 8; ++byte) {
        packet[8 + byte] = static_cast<std::uint8_t>(message.imageId >> (8 * byte));
    }
    packet[16] = static_cast<std::uint8_t>(message.row);
    packet[17] = static_cast<std::uint8_t>(message.row >> 8);
    packet[18] = 0;
    packet[19] = 0;
    if (message.type == ImageMessageType::line) {
        std::copy(message.rgb.begin(), message.rgb.end(), packet.begin() + imageHeaderBytes);
        return packet.size();
    }
    return imageHeaderBytes;
}

} // namespace kmsstv
