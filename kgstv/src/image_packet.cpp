#include "image_packet.hpp"

namespace kmkgstv {

bool parseImageDatagram(const void* data, std::size_t size, ImageMessage& result) noexcept
{
    return decodeImagePacket(data, size, result);
}

detail::ImageDatagram detail::makeImageDatagram(const ImageMessage& message)
{
    using namespace image_wire;
    ImageDatagram datagram;
    auto& bytes = datagram.bytes;
    std::copy(signature.begin(), signature.end(), bytes.begin());
    bytes[5] = static_cast<std::uint8_t>(message.type);
    bytes[6] = static_cast<std::uint8_t>(message.mode);
    bytes[7] = static_cast<std::uint8_t>((message.convolution ? convolutionFlag : 0) |
                                         (message.aborted ? abortedFlag : 0) |
                                         (message.interrupted ? interruptedFlag : 0) |
                                         (message.repair ? repairFlag : 0));
    bytes[8] = static_cast<std::uint8_t>(message.imageId >> 24);
    bytes[9] = static_cast<std::uint8_t>(message.imageId >> 16);
    bytes[10] = static_cast<std::uint8_t>(message.imageId >> 8);
    bytes[11] = static_cast<std::uint8_t>(message.imageId);
    bytes[12] = message.x;
    bytes[13] = message.y;
    bytes[14] = static_cast<std::uint8_t>(message.receivedTiles >> 8);
    bytes[15] = static_cast<std::uint8_t>(message.receivedTiles);
    if (message.type == ImageMessageType::tile) {
        std::copy(message.rgb.begin(), message.rgb.end(), bytes.begin() + imageHeaderBytes);
        datagram.size = maxImageDatagramBytes;
    }
    return datagram;
}

} // namespace kmkgstv
