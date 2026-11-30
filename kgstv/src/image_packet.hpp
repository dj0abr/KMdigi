#pragma once

#include <KMkgstv/UdpImage.hpp>

namespace kmkgstv::detail {

struct ImageDatagram {
    std::array<std::uint8_t, maxImageDatagramBytes> bytes{};
    std::size_t size = imageHeaderBytes;
};

ImageDatagram makeImageDatagram(const ImageMessage& message);

} // namespace kmkgstv::detail
