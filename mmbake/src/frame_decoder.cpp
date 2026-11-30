// SPDX-License-Identifier: GPL-3.0-or-later
// 8APSK receive path from lwkit/hsmodem.
#include "frame_decoder.hpp"

#include "fec.hpp"
#include <algorithm>

namespace kmmmbake::detail {
namespace {

constexpr std::array<std::uint8_t, 255> scramble = {
#include "scrambler_table.inc"
};

} // namespace

std::uint16_t crc16(const std::uint8_t* data, std::size_t size)
{
    std::uint16_t crc = 0xffff;
    for (std::size_t i = 0; i < size; ++i) {
        crc ^= data[i];
        for (unsigned bit = 0; bit < 8; ++bit) {
            crc = (crc >> 1) ^ ((crc & 1) ? 0x8408 : 0);
        }
    }
    return crc;
}

FrameDecoder::FrameDecoder()
{
    constexpr unsigned sync = 0x53e1a6;
    // One 1/7 rotation on the outer ring. Symbol zero stays at the center.
    constexpr std::array<std::uint8_t, 8> rotate{0, 4, 3, 1, 5, 7, 2, 6};
    for (unsigned rotation = 0; rotation < inverse_.size(); ++rotation) {
        for (unsigned symbol = 0; symbol < rotate.size(); ++symbol) {
            auto rotated = symbol;
            for (unsigned step = 0; step < rotation; ++step) {
                rotated = rotate[rotated];
            }
            inverse_[rotation][rotated] = static_cast<std::uint8_t>(symbol);
        }
        for (unsigned n = 0; n < syncSymbols; ++n) {
            auto symbol = (sync >> (3 * (syncSymbols - n - 1))) & 7;
            for (unsigned step = 0; step < rotation; ++step) {
                symbol = rotate[symbol];
            }
            headers_[rotation][n] = static_cast<std::uint8_t>(symbol);
        }
    }
}

std::optional<ReceivedFrame> FrameDecoder::push(std::uint8_t symbol)
{
    symbols_[next_] = symbol;
    next_ = (next_ + 1) % frameSymbols;
    if (filled_ < frameSymbols && ++filled_ < frameSymbols) {
        return {};
    }

    for (unsigned rotation = 0; rotation < inverse_.size(); ++rotation) {
        unsigned errors = 0;
        for (unsigned n = 0; n < syncSymbols && errors <= 2; ++n) {
            errors += symbols_[(next_ + n) % frameSymbols] != headers_[rotation][n];
        }
        if (errors > 2) {
            continue;
        }

        std::array<std::uint8_t, 255> encoded;
        unsigned value = 0;
        unsigned pending = 0;
        unsigned byte = 0;
        for (unsigned n = syncSymbols; n < frameSymbols; ++n) {
            value = (value << 3) | inverse_[rotation][symbols_[(next_ + n) % frameSymbols]];
            pending += 3;
            if (pending >= 8) {
                pending -= 8;
                encoded[byte] = static_cast<std::uint8_t>(value >> pending) ^ scramble[byte];
                ++byte;
            }
        }
        std::array<std::uint8_t, 223> decoded;
        if (!kmhsmodem::detail::reconstruct(encoded, decoded) ||
            crc16(decoded.data(), 221) != ((unsigned(decoded[221]) << 8) | decoded[222])) {
            continue;
        }

        ReceivedFrame frame{};
        frame.type = decoded[1] & 0x0f;
        frame.counter = ((decoded[1] & 0xc0) << 2) | decoded[0];
        frame.status = (decoded[1] >> 4) & 3;
        std::copy_n(decoded.begin() + 2, frame.payload.size(), frame.payload.begin());
        return frame;
    }
    return {};
}

} // namespace kmmmbake::detail
