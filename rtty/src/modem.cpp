#include "modem.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace kmrtty::detail {
namespace {

constexpr float amplitude = 0.5f;
// Give the sound device time to open its streams before sending frames.
constexpr int preambleBits = 48;
constexpr std::size_t maxQueuedSymbols = 2048;

void tune(const Oscillator& oscillator, int hz)
{
    constexpr double radiansPerSample = 6.283185307179586 / RttyInterface::sampleRate;
    nco_crcf_set_frequency(oscillator.get(), static_cast<float>(hz * radiansPerSample));
}

Oscillator makeOscillator(int hz)
{
    Oscillator oscillator(nco_crcf_create(LIQUID_VCO), nco_crcf_destroy);
    if (!oscillator) {
        throw std::runtime_error("Create LiquidDSP oscillator");
    }
    tune(oscillator, hz);
    return oscillator;
}

std::complex<double> correlate(const Oscillator& oscillator, double sample)
{
    float sine, cosine;
    nco_crcf_sincos(oscillator.get(), &sine, &cosine);
    nco_crcf_step(oscillator.get());
    return {sample * cosine, sample * sine};
}

} // namespace

Modulator::Modulator()
    : oscillator_(makeOscillator(markHz)), symbols_{lettersShift},
      samplesLeft_(preambleBits * samplesPerBit) {}

bool Modulator::append(std::string_view text)
{
    auto encoder = encoder_;
    const auto codes = encoder.encode(text);
    if (symbols_.size() + codes.size() > maxQueuedSymbols) {
        return false;
    }

    symbols_.insert(symbols_.end(), codes.begin(), codes.end());
    encoder_ = encoder;
    return true;
}

void Modulator::setTone(bool mark, int length)
{
    tune(oscillator_, mark ? markHz : spaceHz);
    samplesLeft_ = length;
}

void Modulator::nextSegment()
{
    if (frameBit_ == 7) {
        if (symbols_.empty()) {
            // The LTRS idle frame switches the receiver back to letters.
            symbol_ = lettersShift;
            encoder_.resetShift();
        } else {
            symbol_ = symbols_.front();
            symbols_.pop_front();
        }
        frameBit_ = 0;
    }

    if (frameBit_ == 0) {
        setTone(false, samplesPerBit);
    } else if (frameBit_ == 6) {
        setTone(true, 3 * samplesPerBit / 2);
    } else {
        const bool mark = (symbol_ & (1 << (frameBit_ - 1))) != 0;
        setTone(mark, samplesPerBit);
    }
    ++frameBit_;
}

AudioPacket Modulator::render()
{
    AudioPacket packet{};
    for (std::size_t offset = 0; offset < packet.size(); offset += 2) {
        if (samplesLeft_ == 0) {
            nextSegment();
        }
        const float value = nco_crcf_sin(oscillator_.get());
        nco_crcf_step(oscillator_.get());
        const auto sample = static_cast<std::int16_t>(std::lround(32767 * amplitude * value));
        const auto bits = static_cast<std::uint16_t>(sample);
        packet[offset] = static_cast<std::uint8_t>(bits);
        packet[offset + 1] = static_cast<std::uint8_t>(bits >> 8);
        --samplesLeft_;
    }
    return packet;
}

Demodulator::Demodulator()
    : markOscillator_(makeOscillator(markHz)), spaceOscillator_(makeOscillator(spaceHz)) {}

void Demodulator::reset()
{
    history_.fill({});
    sum_ = {};
    cursor_ = 0;
    silence_ = 0;
    mark_ = true;
    armed_ = false;
    framePosition_ = -1;
    decoder_.reset();
}

std::optional<char> Demodulator::consume(std::int16_t pcm)
{
    const double sample = pcm / 32768.0;
    const Correlation next{correlate(markOscillator_, sample),
                           correlate(spaceOscillator_, sample), sample * sample};
    auto& old = history_[cursor_];
    sum_.mark += next.mark - old.mark;
    sum_.space += next.space - old.space;
    sum_.inputPower += next.inputPower - old.inputPower;
    old = next;
    cursor_ = (cursor_ + 1) % windowSize;

    const double markPower = std::norm(sum_.mark);
    const double spacePower = std::norm(sum_.space);
    const double strongest = std::max(markPower, spacePower);
    const bool carrier = strongest > 0.005 && 2 * strongest > 0.17 * windowSize * sum_.inputPower;
    if (carrier) {
        silence_ = 0;
        // Keep the preceding state near a tone transition.
        if (markPower > 1.12 * spacePower) {
            mark_ = true;
        } else if (spacePower > 1.12 * markPower) {
            mark_ = false;
        }
    } else if (silence_ < noCarrierReset) {
        ++silence_;
        if (silence_ == noCarrierReset) {
            decoder_.reset();
        }
    }

    if (silence_ >= samplesPerBit) {
        armed_ = false;
        framePosition_ = -1;
    }

    if (framePosition_ < 0) {
        if (carrier && mark_) {
            armed_ = true;
        } else if (carrier && armed_) {
            armed_ = false;
            framePosition_ = 0;
            untilDecision_ = samplesPerBit / 2;
            code_ = 0;
        }
        return std::nullopt;
    }

    if (--untilDecision_ > 0) {
        return std::nullopt;
    }
    if (!carrier || (framePosition_ == 0 && mark_)) {
        framePosition_ = -1;
        return std::nullopt;
    }
    if (framePosition_ == 6) {
        framePosition_ = -1;
        armed_ = mark_;
        return mark_ ? decoder_.decode(code_) : std::nullopt;
    }

    if (framePosition_ > 0 && mark_) {
        code_ |= static_cast<std::uint8_t>(1 << (framePosition_ - 1));
    }
    ++framePosition_;
    untilDecision_ = samplesPerBit;
    return std::nullopt;
}

} // namespace kmrtty::detail
