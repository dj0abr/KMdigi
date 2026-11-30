#pragma once

#include <KMaudio/SpectrumDatagram.hpp>

#include <complex>

namespace kmaudio::detail {

class Spectrum {
public:
    static constexpr int windowSize = 1024;
    static constexpr int hop = AudioInterface::sampleRate * spectrumFrameMilliseconds / 2000;
    static constexpr int displayHop = 2 * hop;

    explicit Spectrum(SpectrumResolution resolution = SpectrumResolution::standard,
                      bool averaging = true);
    void clear();
    void consume(const std::uint8_t* pcm, std::size_t size);
    std::vector<float> takeFrame();

private:
    void transform();
    void accumulateFrame();

    const int windowSize_;
    const int fftSize_;
    const int frameSamples_;
    const bool averaging_;
    std::vector<float> window_;
    std::vector<float> samples_;
    std::vector<std::complex<float>> roots_;
    std::vector<std::complex<float>> values_;
    std::vector<float> firstFrame_;
    float windowSum_ = 0;
    int cursor_ = 0;
    int untilFrame_;
    bool haveFirstFrame_ = false;
    std::vector<float> pending_;
};

void encodeSpectrumDatagram(std::vector<std::uint8_t>& datagram, std::uint32_t generation,
                            SpectrumResolution resolution, const std::vector<float>& spectrum,
                            const std::vector<float>& waterfall);

} // namespace kmaudio::detail
