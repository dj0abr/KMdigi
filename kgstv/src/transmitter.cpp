#include "transmitter.hpp"

#include "protocol.hpp"
#include "tile.hpp"

#include <algorithm>
#include <cmath>
#include <fstream>
#include <stdexcept>
#include <utility>

namespace kmkgstv::detail {
namespace {

constexpr int sampleRate = KgstvInterface::sampleRate;
constexpr int samplesPerSymbol = sampleRate / baud;
constexpr int scaleOne = 10;
constexpr double tau = 6.28318530717958647692;
static_assert(sampleRate % baud == 0);

void writeLittle(std::ostream& output, std::uint32_t value, int bytes)
{
    for (int i = 0; i < bytes; ++i) {
        output.put(static_cast<char>(value & 0xff));
        value >>= 8;
    }
}

class Signal {
public:
    explicit Signal(double amplitude) : peak_(amplitude * 32767.0) {}

    void append(const Bits& bits, Mode mode = Mode::msk)
    {
        if (mode == Mode::fsk4) {
            for (std::size_t i = 0; i < bits.size(); i += 2) {
                // Pad an incomplete final symbol after coding and whitening.
                const auto lowBit = i + 1 < bits.size() ? bits[i + 1] : 0;
                appendSymbol(1200 + 200 * (2 * bits[i] + lowBit));
            }
            return;
        }
        for (const auto bit : bits) {
            appendSymbol(bit ? 1800 : 1200);
        }
    }

    void silence()
    {
        pcm_.resize(pcm_.size() + 2 * (sampleRate / 10));
    }

    Pcm takePcm() { return std::move(pcm_); }

private:
    void appendSymbol(int frequency)
    {
        const double step = tau * frequency / sampleRate;
        for (int i = 0; i < samplesPerSymbol; ++i) {
            phase_ += step;
            if (phase_ >= tau) {
                phase_ -= tau;
            }
            const auto sample = static_cast<std::uint16_t>(std::lround(peak_ * std::sin(phase_)));
            pcm_.push_back(static_cast<std::uint8_t>(sample));
            pcm_.push_back(static_cast<std::uint8_t>(sample >> 8));
        }
    }

    Pcm pcm_;
    const double peak_;
    double phase_ = 0;
};

} // namespace

Pcm encodeImagePcm(const RgbImage& image, std::string_view callsign,
                   const std::function<bool()>& canceled, Mode mode, bool convolution,
                   double amplitude)
{
    if (!wire::validCallsign(callsign)) {
        throw std::runtime_error("Callsign must contain 1 to 510 visible ASCII characters without '>'");
    }
    Bits callsignBits;
    for (const unsigned char c : callsign) {
        appendBits(callsignBits, c, 8);
    }
    const auto callHeader = wireHeader({Command::callsign, mode, convolution, 0, 0,
                                        scaleOne, callsignBits.size()});
    const auto callPayload = wirePayload(callsignBits, convolution);

    Signal signal(amplitude);
    const auto sendCallsign = [&] {
        signal.append(callHeader);
        signal.append(callPayload, mode);
    };
    signal.silence();
    Bits preamble(256);
    for (std::size_t i = 1; i < preamble.size(); i += 2) {
        preamble[i] = 1;
    }
    signal.append(preamble);
    for (int repeat = 0; repeat < 5; ++repeat) {
        sendCallsign();
    }
    for (int y = 0; y < tileRows; ++y) {
        for (int x = 0; x < tileColumns; ++x) {
            if (canceled && canceled()) {
                return {};
            }
            const int index = y * tileColumns + x;
            if (index > 0 && index % 10 == 0) {
                sendCallsign();
            }
            std::array<std::uint8_t, imageTileBytes> tile;
            for (int row = 0; row < tileSize; ++row) {
                const auto start = ((y * tileSize + row) * imageWidth + x * tileSize) * 3;
                std::copy_n(image.data() + start, tileSize * 3, tile.data() + row * tileSize * 3);
            }
            const auto payload = encodeTile(tile, scaleOne);
            signal.append(wireHeader({Command::image, mode, convolution, x, y, scaleOne, payload.size()}));
            signal.append(wirePayload(payload, convolution), mode);
        }
    }
    sendCallsign();
    const auto end = wireHeader({Command::end, Mode::msk, false, 0, 0, 0, 0});
    for (int repeat = 0; repeat < 3; ++repeat) {
        signal.append(end);
    }
    signal.silence();
    return signal.takePcm();
}

void writeImageWav(const RgbImage& image, std::string_view callsign,
                   const std::filesystem::path& outputPath, Mode mode, bool convolution)
{
    constexpr double wavAmplitude = 0.65;
    const auto pcm = encodeImagePcm(image, callsign, {}, mode, convolution, wavAmplitude);
    std::ofstream output(outputPath, std::ios::binary);
    if (!output) {
        throw std::runtime_error("Cannot open WAV output");
    }
    const auto dataSize = static_cast<std::uint32_t>(pcm.size());
    output.write("RIFF", 4);
    writeLittle(output, 36 + dataSize, 4);
    output.write("WAVEfmt ", 8);
    writeLittle(output, 16, 4); // fmt chunk size
    writeLittle(output, 1, 2);  // integer PCM
    writeLittle(output, 1, 2);  // mono
    writeLittle(output, sampleRate, 4);
    writeLittle(output, 2 * sampleRate, 4);
    writeLittle(output, 2, 2);  // bytes per sample
    writeLittle(output, 16, 2); // bits per sample
    output.write("data", 4);
    writeLittle(output, dataSize, 4);
    output.write(reinterpret_cast<const char*>(pcm.data()), pcm.size());
    output.close();
    if (!output) {
        throw std::runtime_error("Cannot write complete WAV output");
    }
}

} // namespace kmkgstv::detail
