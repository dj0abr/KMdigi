// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "tx_modulator.hpp"
#include <array>
#include <optional>
#include <string>
#include <vector>
namespace kmhsmodem::detail {
using Payload = std::array<std::uint8_t, 219>;
using AirFrame = std::array<std::uint8_t, 258>;
std::uint16_t crc16(const std::uint8_t* data, std::size_t size);
class FrameEncoder {
public:
    FrameEncoder();
    AirFrame encode(const Payload& payload, unsigned type, unsigned status, unsigned counter) const;
private:
    std::array<std::uint8_t, 510> exp_{};
    std::array<unsigned, 256> log_{};
    std::array<std::uint8_t, 33> generator_{};
    std::uint8_t multiply(std::uint8_t a, std::uint8_t b) const;
};
struct ImageTransmission {
    Mode modulation = Mode::apsk8;
    std::vector<AirFrame> frames; // With acquisition and final-frame repeats.
    std::size_t symbols() const { return frames.size() * parameters(modulation).frameSymbols(); }
    std::size_t audioFrames() const { return (symbols() + 30) * parameters(modulation).txSamplesPerSymbol; }
};
std::string jpegFileName(std::string input);
ImageTransmission prepareImage(const std::vector<std::uint8_t>& jpeg, std::string filename, Mode mode = Mode::apsk8);
class FrameSymbols final : public SymbolSource {
public:
    explicit FrameSymbols(const std::vector<AirFrame>& frames, Mode mode = Mode::apsk8) : frames_(frames), mode_(parameters(mode)) {}
    unsigned next() override;
private:
    const std::vector<AirFrame>& frames_;
    std::size_t symbol_ = 0;
    ModeParameters mode_;
};
struct ReceivedFrame {
    unsigned type;
    unsigned counter;
    unsigned status;
    Payload payload;
};

// One rolling frame window, including the possible constellation rotations.
class FrameDecoder {
public:
    explicit FrameDecoder(Mode mode);
    std::optional<ReceivedFrame> push(std::uint8_t symbol);
    void reset() noexcept { next_ = 0; filled_ = 0; }

private:
    const ModeParameters mode_;
    std::array<std::uint8_t, AirFrame{}.size() * 4> symbols_{};
    std::array<std::array<std::uint8_t, 12>, 7> headers_{};
    std::array<std::array<std::uint8_t, 8>, 7> inverse_{};
    unsigned next_ = 0;
    unsigned filled_ = 0;
};

bool isJpeg(const std::vector<std::uint8_t>& jpeg) noexcept;
} // namespace kmhsmodem::detail
