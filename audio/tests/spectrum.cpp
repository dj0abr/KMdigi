#include "spectrum.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <iostream>
#include <stdexcept>

using namespace kmaudio;
using kmaudio::detail::Spectrum;

namespace {

constexpr double tau = 6.283185307179586;
constexpr int sampleRate = AudioInterface::sampleRate;

void check(bool condition, const char* message)
{
    if (!condition) {
        throw std::runtime_error(message);
    }
}

template<class Signal>
void feed(Spectrum& analyzer, int begin, int end, Signal signal)
{
    std::array<std::uint8_t, AudioInterface::capturePacketSamples * 2> pcm{};
    for (int start = begin; start < end; start += AudioInterface::capturePacketSamples) {
        const int count = std::min(AudioInterface::capturePacketSamples, end - start);
        for (int i = 0; i < count; ++i) {
            const auto bits = static_cast<std::uint16_t>(std::lround(signal(start + i)));
            pcm[2 * i] = static_cast<std::uint8_t>(bits);
            pcm[2 * i + 1] = static_cast<std::uint8_t>(bits >> 8);
        }
        analyzer.consume(pcm.data(), 2 * count);
    }
}

void testSpectrum()
{
    Spectrum analyzer;
    constexpr int toneBin = 731;
    constexpr int fftSize = 2 * (spectrumBins - 1);
    const auto signal = [](int sample) { return 16384 * std::sin(tau * toneBin * sample / fftSize); };
    feed(analyzer, 0, Spectrum::windowSize, signal);
    check(analyzer.takeFrame().empty(), "First FFT published before second window");

    const int firstRowAt = Spectrum::windowSize + Spectrum::hop;
    feed(analyzer, Spectrum::windowSize, firstRowAt, signal);
    const auto frame = analyzer.takeFrame();
    check(frame.size() == spectrumBins, "Unexpected spectrum bin count");
    check(std::max_element(frame.begin(), frame.end()) - frame.begin() == toneBin, "Incorrect peak bin");
    check(std::abs(frame[toneBin] + 6.0206f) < 0.05f, "Incorrect dBFS amplitude");

    const int secondRowAt = firstRowAt + Spectrum::displayHop;
    feed(analyzer, firstRowAt, secondRowAt - 1, signal);
    check(analyzer.takeFrame().empty(), "Spectrum published before the next row boundary");
    feed(analyzer, secondRowAt - 1, secondRowAt, signal);
    check(!analyzer.takeFrame().empty(), "Spectrum missing at the next row boundary");
    feed(analyzer, secondRowAt, secondRowAt + Spectrum::hop, signal);
    analyzer.clear();
    feed(analyzer, 0, Spectrum::windowSize, signal);
    check(analyzer.takeFrame().empty(), "Spectrum reset retained part of the old frame");
}

void testSyncPulses()
{
    constexpr int syncHz = 1200;
    const int syncBin = int(std::lround(syncHz / binWidthHz(spectrumBins)));
    constexpr int captureSamples = 6 * Spectrum::displayHop;
    Spectrum analyzer;

    // Check the Martin and Scottie sync pulses across the entire row cadence.
    for (const int syncSamples : {58, 108}) {
        for (int offset = 0; offset < Spectrum::displayHop; offset += 48) {
            analyzer.clear();
            const int syncStart = 2 * Spectrum::displayHop + offset;
            double phase = 0.0;
            std::vector<float> levels;
            for (int start = 0; start < captureSamples; start += AudioInterface::capturePacketSamples) {
                feed(analyzer, start, start + AudioInterface::capturePacketSamples, [&](int sample) {
                    const bool sync = sample >= syncStart && sample < syncStart + syncSamples;
                    const auto value = 16384 * std::sin(phase);
                    phase += tau * (sync ? syncHz : 1900) / sampleRate;
                    return value;
                });
                const auto frame = analyzer.takeFrame();
                if (!frame.empty()) {
                    levels.push_back(frame[syncBin]);
                }
            }
            check(levels.size() == 5, "Unexpected frame count in pulse test");
            check(*std::max_element(levels.begin(), levels.end()) > -38.0f, "Sync pulse too weak");
            check(levels.front() < -65.0f && levels.back() < -65.0f, "Sync energy outside pulse");
        }
    }
}

void testNarrowband()
{
    Spectrum analyzer;
    Spectrum waterfall(SpectrumResolution::narrowband);
    const auto signal = [](int sample) {
        const auto time = double(sample) / sampleRate;
        return 16000 * (std::sin(tau * 2125 * time) + std::sin(tau * 2295 * time));
    };
    const int samples = Spectrum::windowSize + Spectrum::hop + 10 * Spectrum::displayHop;
    int frames = 0;
    int rows = 0;
    std::vector<float> trace, row;
    for (int start = 0; start < samples; start += AudioInterface::capturePacketSamples) {
        const int end = std::min(samples, start + AudioInterface::capturePacketSamples);
        feed(analyzer, start, end, signal);
        feed(waterfall, start, end, signal);
        auto nextTrace = analyzer.takeFrame();
        auto nextRow = waterfall.takeFrame();
        check(nextRow.empty() || !nextTrace.empty(), "Narrowband row must align with standard spectrum");
        if (!nextTrace.empty()) {
            check(rows == 0 || !nextRow.empty(), "Narrowband row missing after warm-up");
            ++frames;
            trace = std::move(nextTrace);
            if (!nextRow.empty()) {
                ++rows;
                row = std::move(nextRow);
            }
        }
    }
    check(frames == 11 && rows == 4, "Unexpected standard or narrowband cadence");
    check(row.size() == narrowbandWaterfallBins, "Unexpected narrowband bin count");

    const auto brightWidth = [](const std::vector<float>& bins, int tone) {
        const auto binWidth = binWidthHz(static_cast<int>(bins.size()));
        const auto begin = bins.cbegin() + int(std::ceil((tone - 60) / binWidth));
        const auto end = bins.cbegin() + int(std::floor((tone + 60) / binWidth)) + 1;
        return std::count_if(begin, end, [](float db) { return db >= -24; }) * binWidth;
    };
    for (const int tone : {2125, 2295}) {
        const int center = int(std::lround(tone / binWidthHz(narrowbandWaterfallBins)));
        const auto peak = std::max_element(row.cbegin() + center - 4, row.cbegin() + center + 5);
        check(peak - row.cbegin() == center, "Incorrect RTTY tone bin");
        const auto width = brightWidth(row, tone);
        check(width > 0 && width < 8.0 && width < brightWidth(trace, tone) / 4,
              "RTTY tone is too wide");
    }
}

void testWaterfallText()
{
    constexpr auto resolution = SpectrumResolution::waterfallText;
    constexpr int windowSamples = wire::sampleRate * 64 / 1000;
    constexpr int displaySamples = wire::sampleRate * waterfallTextFrameMilliseconds / 1000;
    constexpr int firstFrame = windowSamples + displaySamples / 2;
    const int bin = int(std::lround(1000 / binWidthHz(spectrumBins)));
    const auto burst = [](int sample) {
        return sample < displaySamples / 2 ? 16384 * std::sin(tau * 1000 * sample / sampleRate) : 0.;
    };
    Spectrum raw(resolution, defaultSpectrumAveraging(resolution));
    Spectrum averaged(resolution, true);

    feed(raw, 0, firstFrame - 1, burst);
    check(raw.takeFrame().empty(), "Waterfall text row arrived early");
    feed(raw, firstFrame - 1, firstFrame, burst);
    feed(averaged, 0, firstFrame, burst);
    const auto rawRow = raw.takeFrame();
    const auto averagedRow = averaged.takeFrame();
    check(rawRow.size() == spectrumBins && averagedRow.size() == spectrumBins,
          "Waterfall text FFTs are not aligned");
    check(rawRow[bin] == -120.0f && averagedRow[bin] > -90.0f,
          "The unaveraged row retained a tone from the previous FFT");

    const auto nextFrame = firstFrame + displaySamples;
    feed(raw, firstFrame, nextFrame - 1, burst);
    check(raw.takeFrame().empty(), "Waterfall text row arrived before the 20 ms interval");
    feed(raw, nextFrame - 1, nextFrame, burst);
    check(raw.takeFrame().size() == spectrumBins, "Missing 20 ms waterfall text row");
}

void testDatagram()
{
    std::vector<std::uint8_t> packet;
    const std::vector<float> trace(spectrumBins, -24.25f);
    const std::vector<float> row(narrowbandWaterfallBins, -52.5f);
    SpectrumFrame decoded;
    using kmaudio::detail::encodeSpectrumDatagram;

    encodeSpectrumDatagram(packet, 0x12345678, SpectrumResolution::standard, trace, {});
    check(packet[8] == 0x78 && packet[11] == 0x12, "Generation must be little endian");
    check(decodeSpectrumDatagram(packet.data(), packet.size(), decoded), "Standard packet failed to decode");
    check(decoded.generation == 0x12345678 && decoded.resolution == SpectrumResolution::standard &&
          decoded.spectrum == trace && decoded.waterfall.empty(), "Standard packet did not round-trip");

    encodeSpectrumDatagram(packet, 7, SpectrumResolution::narrowband, trace, {});
    check(decodeSpectrumDatagram(packet.data(), packet.size(), decoded) && decoded.waterfall.empty() &&
          decoded.resolution == SpectrumResolution::narrowband, "Narrowband warm-up packet failed");
    encodeSpectrumDatagram(packet, 7, SpectrumResolution::narrowband, trace, row);
    check(decodeSpectrumDatagram(packet.data(), packet.size(), decoded) && decoded.generation == 7 &&
          decoded.spectrum == trace && decoded.waterfall == row, "Narrowband packet did not round-trip");

    check(!decodeSpectrumDatagram(packet.data(), packet.size() - 1, decoded), "Truncated packet accepted");
    packet[5] = 0;
    check(!decodeSpectrumDatagram(packet.data(), packet.size(), decoded), "Standard packet with extra row accepted");
    packet[5] = 1;
    packet[4] = 0;
    check(!decodeSpectrumDatagram(packet.data(), packet.size(), decoded), "Unknown protocol version accepted");
    check(decoded.generation == 7 && decoded.waterfall == row, "Malformed packet changed the last frame");

    encodeSpectrumDatagram(packet, 9, SpectrumResolution::waterfallText, trace, {});
    check(packet[5] == 2 && decodeSpectrumDatagram(packet.data(), packet.size(), decoded) &&
          decoded.generation == 9 && decoded.resolution == SpectrumResolution::waterfallText &&
          decoded.spectrum == trace && decoded.waterfall.empty(), "Waterfall text packet did not round-trip");
    packet[5] = 3;
    check(!decodeSpectrumDatagram(packet.data(), packet.size(), decoded), "Unknown resolution accepted");
}

} // namespace

int main()
{
    try {
        testSpectrum();
        testSyncPulses();
        testNarrowband();
        testWaterfallText();
        testDatagram();
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
