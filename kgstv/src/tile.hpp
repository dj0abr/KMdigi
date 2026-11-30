#pragma once

#include "protocol.hpp"
#include <KMkgstv/UdpImage.hpp>

namespace kmkgstv::detail {

bool decodeTile(const Bits& bits, int scale, std::array<std::uint8_t, imageTileBytes>& rgb);
Bits encodeTile(const std::array<std::uint8_t, imageTileBytes>& rgb, int scale);

} // namespace kmkgstv::detail
