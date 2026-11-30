#pragma once

#include <KMsstv/UdpImage.hpp>

namespace kmsstv::detail {

std::size_t encodeImageDatagram(const ImageMessage& message,
                                std::array<std::uint8_t, maxImageDatagramBytes>& packet);

} // namespace kmsstv::detail
