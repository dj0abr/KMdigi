#pragma once

#include <KMkgstv/KMkgstv.hpp>
#include <KMkgstv/ImagePacket.hpp>

namespace kmkgstv {

// Returns false for an unsupported, truncated or malformed datagram.
KMKGSTV_EXPORT bool parseImageDatagram(const void* data, std::size_t size,
                                      ImageMessage& result) noexcept;

} // namespace kmkgstv
