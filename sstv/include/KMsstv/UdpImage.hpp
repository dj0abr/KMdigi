#pragma once

#include <KMsstv/KMsstv.hpp>
#include <KMsstv/ImagePacket.hpp>

namespace kmsstv {

// Validates a version-1 KSST datagram. See README.md for the wire format.
KMSSTV_EXPORT bool decodeImageDatagram(const void* data, std::size_t size,
                                      ImageMessage& message) noexcept;

} // namespace kmsstv
