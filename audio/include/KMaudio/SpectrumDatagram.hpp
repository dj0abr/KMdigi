#pragma once

#include <KMaudio/KMaudio.hpp>

#include <KMaudio/SpectrumPacket.hpp>

namespace kmaudio {

// Decodes one KMSP UDP datagram. Invalid input leaves frame unchanged.
KMAUDIO_EXPORT bool decodeSpectrumDatagram(const void* data, std::size_t size, SpectrumFrame& frame);

} // namespace kmaudio
