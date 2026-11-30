#include "spectrum.hpp"

#include <algorithm>
#include <cmath>
#include <utility>

namespace kmaudio::detail {
namespace {

constexpr double tau = 6.283185307179586;
// Align the long and short windows to the same 80 ms display boundaries.
constexpr int narrowWindowSize = Spectrum::windowSize + 7 * Spectrum::displayHop;
constexpr int textWindowSize = wire::sampleRate * 64 / 1000;

int windowSamples(SpectrumResolution resolution)
{
    switch (resolution) {
    case SpectrumResolution::narrowband: return narrowWindowSize;
    case SpectrumResolution::waterfallText: return textWindowSize;
    default: return Spectrum::windowSize;
    }
}

} // namespace

Spectrum::Spectrum(SpectrumResolution resolution, bool averaging)
    : windowSize_(windowSamples(resolution)), fftSize_(2 * (waterfallBins(resolution) - 1)),
      frameSamples_(wire::sampleRate * spectrumFramePeriod(resolution) / 1000),
      averaging_(averaging), window_(windowSize_), samples_(windowSize_),
      roots_(fftSize_ / 2), values_(fftSize_), firstFrame_(fftSize_ / 2 + 1)
{
    clear();
    for (int i = 0; i < windowSize_; ++i) {
        window_[i] = static_cast<float>(0.5 * (1.0 - std::cos(tau * i / (windowSize_ - 1))));
        windowSum_ += window_[i];
    }
    for (int i = 0; i < fftSize_ / 2; ++i) {
        roots_[i] = std::polar(1.0f, static_cast<float>(-tau * i / fftSize_));
    }
}

void Spectrum::clear()
{
    cursor_ = 0;
    // With averaging off, start at the same publication boundary as with it on.
    untilFrame_ = windowSize_ + (averaging_ ? 0 : frameSamples_ / 2);
    haveFirstFrame_ = false;
    pending_.clear();
}

void Spectrum::consume(const std::uint8_t* pcm, std::size_t size)
{
    for (std::size_t i = 0; i + 1 < size; i += 2) {
        const int bits = pcm[i] | (pcm[i + 1] << 8);
        const int sample = bits < 32768 ? bits : bits - 65536;
        samples_[cursor_] = sample / 32768.0f;
        cursor_ = (cursor_ + 1) % windowSize_;
        if (--untilFrame_ == 0) {
            accumulateFrame();
            untilFrame_ = averaging_ ? frameSamples_ / 2 : frameSamples_;
        }
    }
}

std::vector<float> Spectrum::takeFrame()
{
    return std::exchange(pending_, {});
}

void Spectrum::accumulateFrame()
{
    transform();
    const int nyquist = fftSize_ / 2;
    const auto normalization = 1.0f / (windowSum_ * windowSum_);
    const auto power = [&](int i) {
        const auto factor = i == 0 || i == nyquist ? 1.0f : 4.0f;
        return factor * std::norm(values_[i]) * normalization;
    };

    if (averaging_ && !haveFirstFrame_) {
        for (int i = 0; i <= nyquist; ++i) {
            firstFrame_[i] = power(i);
        }
        haveFirstFrame_ = true;
        return;
    }

    pending_.resize(nyquist + 1);
    for (int i = 0; i <= nyquist; ++i) {
        auto displayed = power(i);
        if (averaging_) {
            // Blend mean and peak power so a brief sync burst costs at most 1.25 dB.
            const auto mean = (firstFrame_[i] + displayed) * 0.5f;
            const auto peak = std::max(firstFrame_[i], displayed);
            displayed = (mean + peak) * 0.5f;
        }
        pending_[i] = 10.0f * std::log10(std::max(displayed, 1.0e-12f));
    }
    haveFirstFrame_ = false;
}

void Spectrum::transform()
{
    // Zero padding samples the same windowed spectrum on a finer frequency grid.
    std::fill(values_.begin(), values_.end(), std::complex<float>{});
    for (int i = 0, reversed = 0; i < windowSize_; ++i) {
        values_[reversed] = samples_[(cursor_ + i) % windowSize_] * window_[i];
        int bit = fftSize_ / 2;
        while (bit && (reversed & bit)) {
            reversed ^= bit;
            bit >>= 1;
        }
        reversed ^= bit;
    }
    for (int span = 2; span <= fftSize_; span *= 2) {
        for (int start = 0; start < fftSize_; start += span) {
            for (int i = 0; i < span / 2; ++i) {
                const auto even = values_[start + i];
                const auto odd = values_[start + i + span / 2] * roots_[i * (fftSize_ / span)];
                values_[start + i] = even + odd;
                values_[start + i + span / 2] = even - odd;
            }
        }
    }
}

} // namespace kmaudio::detail
