// SPDX-License-Identifier: GPL-3.0-or-later
#include "protocol.hpp"

#include "fec.hpp"
#include <algorithm>
#include <utility>
#include <stdexcept>
namespace kmhsmodem::detail {
namespace {
constexpr AirFrame sync{0x53, 0xe1, 0xa6};
constexpr std::array<std::uint8_t, 255> scramble = {
#include "scrambler_table.inc"
};
unsigned symbolAt(const AirFrame& frame, std::size_t symbol, unsigned bits) {
    const auto bit = symbol * bits;
    unsigned value = 0;
    for (unsigned n = 0; n < bits; ++n) value = (value << 1) | ((frame[(bit + n) / 8] >> (7 - (bit + n) % 8)) & 1);
    return value;
}
}
std::uint16_t crc16(const std::uint8_t* data, std::size_t size) {
    std::uint16_t crc = 0xffff;
    for (std::size_t n = 0; n < size; ++n) {
        crc ^= data[n];
        for (unsigned bit = 0; bit < 8; ++bit) crc = (crc >> 1) ^ ((crc & 1) ? 0x8408 : 0);
    }
    return crc;
}
FrameEncoder::FrameEncoder() {
    unsigned value = 1;
    for (unsigned n = 0; n < 255; ++n) {
        exp_[n] = static_cast<std::uint8_t>(value); log_[value] = n;
        value <<= 1; if (value & 0x100) value ^= 0x187;
    }
    for (unsigned n = 255; n < exp_.size(); ++n) exp_[n] = exp_[n - 255];
    // Descending powers, product (x + alpha^120) ... (x + alpha^151).
    generator_[0] = 1;
    for (unsigned root = 0; root < 32; ++root) {
        std::array<std::uint8_t, 33> next{};
        for (unsigned n = 0; n <= root; ++n) {
            next[n] ^= generator_[n];
            next[n + 1] ^= multiply(generator_[n], exp_[120 + root]);
        }
        generator_ = next;
    }
}
std::uint8_t FrameEncoder::multiply(std::uint8_t a, std::uint8_t b) const {
    return a && b ? exp_[log_[a] + log_[b]] : 0;
}
AirFrame FrameEncoder::encode(const Payload& payload, unsigned type, unsigned status, unsigned counter) const {
    if (type > 15 || status > 3 || counter > 1023) throw std::invalid_argument("Invalid HS-Modem frame fields");
    std::array<std::uint8_t, 255> block{};
    block[0] = static_cast<std::uint8_t>(counter);
    block[1] = static_cast<std::uint8_t>(((counter >> 8) << 6) | (status << 4) | type);
    std::copy(payload.begin(), payload.end(), block.begin() + 2);
    const auto crc = crc16(block.data(), 221); block[221] = crc >> 8; block[222] = crc & 255;
    auto parity = block;
    for (unsigned n = 0; n < 223; ++n) {
        const auto coefficient = parity[n];
        for (unsigned j = 1; j <= 32; ++j) parity[n + j] ^= multiply(generator_[j], coefficient);
    }
    std::copy(parity.begin() + 223, parity.end(), block.begin() + 223);
    auto air = sync;
    for (std::size_t n = 0; n < block.size(); ++n) air[3 + n] = block[n] ^ scramble[n];
    return air;
}
std::string jpegFileName(std::string input) {
    const auto slash = input.find_last_of("/\\"); if (slash != std::string::npos) input.erase(0, slash + 1);
    const auto dot = input.find_last_of('.'); if (dot != std::string::npos) input.resize(dot);
    std::string name;
    for (const unsigned char c : input) {
        if (name.size() == 46) break;
        name += ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                 (c >= '0' && c <= '9') || c == '-' || c == '_') ? static_cast<char>(c) : '_';
    }
    if (name.empty()) name = "image";
    return name + ".jpg";
}
ImageTransmission prepareImage(const std::vector<std::uint8_t>& jpeg, std::string filename, Mode mode) {
    if (jpeg.empty() || jpeg.size() > wire::maxTxJpegBytes)
        throw std::invalid_argument("JPEG must contain 1..200000 bytes");
    ImageTransmission result;
    result.modulation = mode;
    const auto name = jpegFileName(std::move(filename));
    const auto fileId = crc16(jpeg.data(), jpeg.size());
    std::vector<std::uint8_t> content(55 + jpeg.size());
    std::copy(name.begin(), name.end(), content.begin());
    content[50] = fileId >> 8;
    content[51] = fileId & 255;
    content[52] = (jpeg.size() >> 16) & 255; content[53] = (jpeg.size() >> 8) & 255; content[54] = jpeg.size() & 255;
    std::copy(jpeg.begin(), jpeg.end(), content.begin() + 55);
    const auto fileFrames = (content.size() + 218) / 219;
    result.frames.reserve(fileFrames + 26);
    FrameEncoder encoder;
    for (std::size_t frame = 0; frame < fileFrames; ++frame) {
        Payload payload{};
        const auto at = frame * 219; const auto count = std::min<std::size_t>(219, content.size() - at);
        std::copy_n(content.begin() + at, count, payload.begin());
        const unsigned status = fileFrames == 1 ? 3 : frame == 0 ? 0 : frame + 1 == fileFrames ? 2 : 1;
        const auto air = encoder.encode(payload, 2, status, frame);
        // Original first send plus 21 repeats: ~7.6 s in 8APSK, ~10.3 s in QPSK4410.
        const unsigned copies = frame == 0 ? 22 : frame + 1 == fileFrames ? 6 : 1;
        for (unsigned copy = 0; copy < copies; ++copy) result.frames.push_back(air);
    }
    return result;
}
unsigned FrameSymbols::next() {
    if (symbol_ >= frames_.size() * mode_.frameSymbols()) return SymbolSource::silence; // Flush the RRC with actual zero baseband.
    const auto at = symbol_++;
    return symbolAt(frames_[at / mode_.frameSymbols()], at % mode_.frameSymbols(), mode_.bitsPerSymbol);
}

FrameDecoder::FrameDecoder(Mode mode) : mode_(parameters(mode))
{
    // One 1/7 rotation in the HS-Modem 8APSK constellation. The center stays put.
    constexpr std::array<std::uint8_t, 8> apskRotation{0, 4, 3, 1, 5, 7, 2, 6};
    const unsigned bits = mode_.bitsPerSymbol;
    const unsigned points = 1u << bits;
    for (unsigned rotation = 0; rotation < (bits == 3 ? 7u : 4u); ++rotation) {
        for (unsigned symbol = 0; symbol < points; ++symbol) {
            unsigned rotated = symbol;
            for (unsigned step = 0; step < rotation; ++step) {
                rotated = bits == 3 ? apskRotation[rotated] : (rotated + 1) % 4;
            }
            inverse_[rotation][rotated] = static_cast<std::uint8_t>(symbol);
        }
        for (unsigned n = 0; n < 24 / bits; ++n) {
            auto symbol = symbolAt(sync, n, bits);
            for (unsigned step = 0; step < rotation; ++step) {
                symbol = bits == 3 ? apskRotation[symbol] : (symbol + 1) % 4;
            }
            headers_[rotation][n] = static_cast<std::uint8_t>(symbol);
        }
    }
}

std::optional<ReceivedFrame> FrameDecoder::push(std::uint8_t symbol)
{
    const unsigned length = mode_.frameSymbols();
    const unsigned bits = mode_.bitsPerSymbol;
    symbols_[next_] = symbol;
    next_ = (next_ + 1) % length;
    if (filled_ < length) {
        ++filled_;
        if (filled_ < length) {
            return {};
        }
    }

    const unsigned headerLength = 24 / bits;
    for (unsigned rotation = 0; rotation < (bits == 3 ? 7u : 4u); ++rotation) {
        unsigned errors = 0;
        for (unsigned n = 0; n < headerLength && errors <= 2; ++n) {
            errors += symbols_[(next_ + n) % length] != headers_[rotation][n];
        }
        if (errors > 2) {
            continue;
        }

        std::array<std::uint8_t, 255> encoded;
        unsigned value = 0;
        unsigned pending = 0;
        std::size_t byte = 0;
        for (unsigned n = headerLength; n < length; ++n) {
            value = (value << bits) | inverse_[rotation][symbols_[(next_ + n) % length]];
            pending += bits;
            if (pending >= 8) {
                pending -= 8;
                encoded[byte] = static_cast<std::uint8_t>(value >> pending) ^ scramble[byte];
                ++byte;
            }
        }
        std::array<std::uint8_t, 223> decoded;
        if (!reconstruct(encoded, decoded) ||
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

bool isJpeg(const std::vector<std::uint8_t>& jpeg) noexcept
{
    return jpeg.size() >= 5 && jpeg[0] == 0xff && jpeg[1] == 0xd8 && jpeg[2] == 0xff &&
        jpeg[jpeg.size() - 2] == 0xff && jpeg.back() == 0xd9;
}

} // namespace kmhsmodem::detail
