#include "protocol.hpp"

#include <algorithm>
#include <array>
#include <limits>

namespace kmkgstv::detail {
namespace {

constexpr std::string_view whitening =
    "1110110011000100100111001111100100000100011010101001101101001010"
    "000101100001100101111111010110111011110001110100010101110000001";
static_assert(whitening.size() == 127 && syncWord.size() == 63);

constexpr int parity(unsigned mask)
{
    mask ^= mask >> 4;
    mask ^= mask >> 2;
    return static_cast<int>((mask ^ (mask >> 1)) & 1);
}

// Generator masks reflected for a shift register with the newest bit at bit zero.
constexpr std::array<unsigned, 2> generators{0155, 0117};

bool whiteningBit(std::size_t index)
{
    return whitening[index % whitening.size()] == '1';
}

void appendWhitenedConvolution(Bits& output, const Bits& bits)
{
    unsigned state = 0;
    std::size_t index = 0;
    for (const auto bit : bits) {
        state = (state << 1) | bit;
        for (const auto mask : generators) {
            output.push_back(static_cast<std::uint8_t>(parity(state & mask) ^ whiteningBit(index++)));
        }
    }
}

unsigned read(const Bits& bits, std::size_t start, std::size_t count)
{
    unsigned value = 0;
    for (std::size_t i = 0; i < count; ++i) {
        value = (value << 1) | bits[start + i];
    }
    return value;
}

std::uint16_t crc(const Bits& bits, std::size_t count)
{
    std::uint16_t value = 0x1d0f;
    for (std::size_t i = 0; i < count; ++i) {
        const bool feedback = ((value >> 15) ^ bits[i]) != 0;
        value = static_cast<std::uint16_t>(value << 1);
        if (feedback) {
            value ^= 0x1021;
        }
    }
    return value;
}

} // namespace

void appendBits(Bits& bits, unsigned value, int width)
{
    for (int shift = width; shift-- > 0;) {
        bits.push_back(static_cast<std::uint8_t>((value >> shift) & 1));
    }
}

bool Header::hasPayload() const
{
    return command != Command::end && command != Command::abort && command != Command::request;
}

std::size_t Header::codedPayloadSize() const
{
    return hasPayload() ? (payloadSize + crcSize) * (convolution ? 2 : 1) : 0;
}

std::size_t Header::payloadSymbols() const
{
    const auto size = codedPayloadSize();
    return mode == Mode::fsk4 ? (size + 1) / 2 : size;
}

std::optional<Header> parseHeader(const Bits& bits)
{
    if (bits.size() != headerSize || read(bits, 0, 4) != 0 || !checkCrc(bits)) {
        return std::nullopt;
    }
    auto command = static_cast<Command>(read(bits, 4, 4));
    const auto mode = bits[9] ? Mode::fsk4 : Mode::msk;
    const Header header{command, mode, bits[8] != 0, static_cast<int>(read(bits, 10, 6)),
                        static_cast<int>(read(bits, 16, 6)), static_cast<int>(read(bits, 22, 4)),
                        read(bits, 26, 12)};
    if (command > Command::callsign || (!header.hasPayload() && header.payloadSize != 0)) {
        return std::nullopt;
    }
    if ((command == Command::image || command == Command::repair || command == Command::request) &&
        (header.x >= tileColumns || header.y >= tileRows)) {
        return std::nullopt;
    }
    if ((command == Command::text || command == Command::callsign) && header.payloadSize % 8 != 0) {
        return std::nullopt;
    }
    return header;
}

bool checkCrc(const Bits& bits)
{
    if (bits.size() < crcSize) {
        return false;
    }
    const auto content = bits.size() - crcSize;
    return crc(bits, content) == read(bits, content, crcSize);
}

void dewhiten(SoftBits& bits)
{
    for (std::size_t i = 0; i < bits.size(); ++i) {
        if (whiteningBit(i)) {
            bits[i] = -bits[i];
        }
    }
}

Bits convolutionDecode(const SoftBits& bits)
{
    constexpr unsigned states = 64;
    std::array<float, states> scores{}, next{};
    scores.fill(-std::numeric_limits<float>::infinity());
    scores[0] = 0;
    std::vector<std::uint64_t> trace(bits.size() / 2);
    for (std::size_t t = 0; t < trace.size(); ++t) {
        const float first = bits[2 * t];
        const float second = bits[2 * t + 1];
        for (unsigned destination = 0; destination < states; ++destination) {
            const unsigned prior = destination >> 1;
            const float a = (parity(destination & generators[0]) ? first : -first) +
                            (parity(destination & generators[1]) ? second : -second);
            const unsigned other = destination | states;
            const float b = (parity(other & generators[0]) ? first : -first) +
                            (parity(other & generators[1]) ? second : -second);
            const float low = scores[prior] + a;
            const float high = scores[prior | (states / 2)] + b;
            next[destination] = std::max(low, high);
            if (high > low) {
                trace[t] |= std::uint64_t{1} << destination;
            }
        }
        scores = next;
    }

    Bits decoded(trace.size());
    auto state = static_cast<unsigned>(std::max_element(scores.begin(), scores.end()) - scores.begin());
    for (auto t = trace.size(); t-- > 0;) {
        decoded[t] = static_cast<std::uint8_t>(state & 1);
        const auto high = static_cast<unsigned>((trace[t] >> state) & 1);
        state = (state >> 1) | (high * (states / 2));
    }
    return decoded;
}

Bits wireHeader(const Bits& bits)
{
    Bits result;
    result.reserve(syncWord.size() + codedHeaderSize);
    for (char bit : syncWord) {
        result.push_back(static_cast<std::uint8_t>(bit == '1'));
    }
    appendWhitenedConvolution(result, bits);
    return result;
}

Bits wireHeader(const Header& header)
{
    Bits bits;
    bits.reserve(headerSize);
    appendBits(bits, 0, 4);
    appendBits(bits, static_cast<unsigned>(header.command), 4);
    appendBits(bits, header.convolution, 1);
    appendBits(bits, header.mode == Mode::fsk4, 1);
    appendBits(bits, header.x, 6);
    appendBits(bits, header.y, 6);
    appendBits(bits, header.scale, 4);
    appendBits(bits, static_cast<unsigned>(header.payloadSize), 12);
    appendBits(bits, crc(bits, bits.size()), crcSize);
    return wireHeader(bits);
}

Bits wirePayload(const Bits& bits, bool convolution)
{
    auto withCrc = bits;
    appendBits(withCrc, crc(bits, bits.size()), crcSize);
    if (convolution) {
        Bits result;
        result.reserve(2 * withCrc.size());
        appendWhitenedConvolution(result, withCrc);
        return result;
    }
    for (std::size_t i = 0; i < withCrc.size(); ++i) {
        withCrc[i] ^= whiteningBit(i);
    }
    return withCrc;
}

} // namespace kmkgstv::detail
