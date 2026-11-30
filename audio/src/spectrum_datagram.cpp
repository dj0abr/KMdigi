#include "spectrum.hpp"

namespace kmaudio {
namespace {

void writeUint32(std::uint8_t* bytes, std::uint32_t value)
{
    for (int i = 0; i < 4; ++i) {
        bytes[i] = static_cast<std::uint8_t>(value >> (8 * i));
    }
}

void writeLevels(std::uint8_t* bytes, const std::vector<float>& levels)
{
    for (const auto level : levels) {
        std::uint32_t bits;
        std::memcpy(&bits, &level, sizeof(bits));
        writeUint32(bytes, bits);
        bytes += sizeof(bits);
    }
}

} // namespace

bool decodeSpectrumDatagram(const void* data, std::size_t size, SpectrumFrame& frame)
{
    return decodeSpectrumPacket(data, size, frame);
}

void detail::encodeSpectrumDatagram(std::vector<std::uint8_t>& datagram, std::uint32_t generation,
                                    SpectrumResolution resolution, const std::vector<float>& spectrum,
                                    const std::vector<float>& waterfall)
{
    using namespace spectrum_wire;
    datagram.resize(headerBytes + spectrumBytes + waterfall.size() * sizeof(float));
    auto* bytes = datagram.data();
    std::copy(prefix.begin(), prefix.end(), bytes);
    bytes[5] = static_cast<std::uint8_t>(resolution);
    bytes[6] = bytes[7] = 0;
    writeUint32(bytes + 8, generation);
    writeLevels(bytes + headerBytes, spectrum);
    writeLevels(bytes + headerBytes + spectrumBytes, waterfall);
}

} // namespace kmaudio
