#pragma once

#include <KMkgstv/KMkgstv.hpp>

#include <cstddef>
#include <optional>
#include <string_view>
#include <vector>

namespace kmkgstv::detail {

using Bits = std::vector<std::uint8_t>;
using SoftBits = std::vector<float>;

inline constexpr std::string_view syncWord =
    "000011100001001000110110010110101110111100110001010100111111010";
inline constexpr std::size_t crcSize = 16;
inline constexpr std::size_t headerSize = 54;
inline constexpr std::size_t codedHeaderSize = 2 * headerSize;
inline constexpr std::size_t maxPayloadSize = (1 << 12) - 1;
inline constexpr int baud = 1200;

enum class Command : std::uint8_t { text, image, repair, end, request, abort, callsign };

struct Header {
    Command command;
    Mode mode;
    bool convolution;
    int x;
    int y;
    int scale;
    std::size_t payloadSize;

    bool hasPayload() const;
    std::size_t codedPayloadSize() const;
    std::size_t payloadSymbols() const;
};

std::optional<Header> parseHeader(const Bits& bits);
bool checkCrc(const Bits& bits);
void dewhiten(SoftBits& bits);
Bits convolutionDecode(const SoftBits& bits);
Bits wireHeader(const Bits& bits);
Bits wireHeader(const Header& header);
Bits wirePayload(const Bits& bits, bool convolution);
void appendBits(Bits& bits, unsigned value, int width);

} // namespace kmkgstv::detail
