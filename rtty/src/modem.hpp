#pragma once

#include "ita2.hpp"

#include <KMrtty/KMrtty.hpp>

#include <array>
#include <complex>
#include <deque>
#include <liquid/liquid.h>
#include <memory>
#include <type_traits>

namespace kmrtty::detail {

// 45.4545... Bd is one bit every 22 ms.
constexpr int samplesPerBit = 264;
constexpr int markHz = 2125;
constexpr int spaceHz = 2295;
using AudioPacket = std::array<std::uint8_t, RttyInterface::audioPacketSamples * 2>;
using Oscillator = std::unique_ptr<std::remove_pointer_t<nco_crcf>, decltype(&nco_crcf_destroy)>;

class Modulator {
public:
    Modulator();

    bool append(std::string_view text);
    AudioPacket render();

private:
    void setTone(bool mark, int length);
    void nextSegment();

    Oscillator oscillator_;
    Ita2Encoder encoder_;
    std::deque<std::uint8_t> symbols_;
    int samplesLeft_;
    int frameBit_ = 7;
    std::uint8_t symbol_ = 0;
};

class Demodulator {
public:
    Demodulator();

    std::optional<char> consume(std::int16_t pcm);
    void reset();

private:
    struct Correlation {
        std::complex<double> mark;
        std::complex<double> space;
        double inputPower = 0;
    };

    // Two periods of the 170 Hz tone difference, shorter than one bit.
    static constexpr int windowSize = 141;
    static constexpr int noCarrierReset = RttyInterface::sampleRate / 4;

    Oscillator markOscillator_;
    Oscillator spaceOscillator_;
    std::array<Correlation, windowSize> history_{};
    Correlation sum_{};
    int cursor_ = 0;
    int silence_ = 0;
    bool mark_ = true;
    bool armed_ = false;
    int framePosition_ = -1;
    int untilDecision_ = 0;
    std::uint8_t code_ = 0;
    Ita2Decoder decoder_;
};

} // namespace kmrtty::detail
