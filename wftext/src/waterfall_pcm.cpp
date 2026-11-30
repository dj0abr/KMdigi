// SPDX-License-Identifier: GPL-3.0-or-later
// Adapted from hs-stv's waterfall_text.cpp and DJ0ABR's QO100_TRX2 tone comb.
#include "waterfall_pcm.hpp"

#include <KMwaterfalltext/WaterfallTextProtocol.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <stdexcept>

namespace kmwaterfalltext::detail {
namespace {

constexpr double pi = 3.14159265358979323846;
constexpr unsigned bands = 9, columns = 7, firstHz = 525, stepHz = 25;
constexpr unsigned tonesPerBand = 7, bandStep = 9, pauseMs = 300;
constexpr unsigned sampleRate = kmaudio::wire::sampleRate;
constexpr unsigned periodSamples = sampleRate / stepHz;
constexpr unsigned rampSamples = sampleRate / 100;
static_assert(sampleRate % stepHz == 0 && wire::minRowMs % audioPacketMs == 0 &&
              wire::rowStepMs % audioPacketMs == 0 && pauseMs % audioPacketMs == 0);

using Glyph = std::array<unsigned, bands>;
const std::map<char, Glyph> font{
#include "waterfall_font.inc"
};

std::vector<unsigned> rasterize(std::string_view text)
{
    if (text.size() > wire::maxTextBytes) {
        throw std::invalid_argument("Waterfall text exceeds 24 characters");
    }
    const auto first = text.find_first_not_of(' ');
    if (first == text.npos) {
        throw std::invalid_argument("Waterfall text is empty");
    }
    text = text.substr(first, text.find_last_not_of(' ') - first + 1);

    // An immediate dot gives audio-operated PTT time to settle before the text.
    constexpr unsigned dot = (1u << 7) | (1u << 8);
    std::vector<unsigned> raster{dot, dot, dot, dot, dot, 0};
    for (char c : text) {
        if (c >= 'a' && c <= 'z') {
            c -= 'a' - 'A';
        }
        const auto glyph = font.find(c);
        if (glyph == font.end()) {
            throw std::invalid_argument("Unsupported waterfall character");
        }
        // Render each column in time order with the glyph top at the low end of the spectrum.
        for (unsigned column = 0; column < columns; ++column) {
            unsigned mask = 0;
            for (unsigned band = 0; band < bands; ++band) {
                if (glyph->second[band] & (1u << (columns - 1 - column))) {
                    mask |= 1u << band;
                }
            }
            raster.push_back(mask);
        }
        raster.push_back(0);
    }
    raster.pop_back(); // No separator after the last character.
    return raster;
}

using TonePeriod = std::array<double, periodSamples>;

std::array<TonePeriod, bands> makeBandPeriods()
{
    std::array<TonePeriod, bands> periods{};
    constexpr unsigned toneCount = (bands - 1) * bandStep + tonesPerBand;
    for (unsigned band = 0; band < bands; ++band) {
        for (unsigned tone = 0; tone < tonesPerBand; ++tone) {
            const auto bin = band * bandStep + tone;
            const auto hz = firstHz + bin * stepHz;
            const double phase = pi * bin * (double(bin) - 1) / toneCount;
            for (unsigned i = 0; i < periodSamples; ++i) {
                periods[band][i] += std::cos(2 * pi * hz * i / sampleRate + phase);
            }
        }
    }
    return periods;
}

} // namespace

std::vector<std::uint8_t> renderPcm(std::string_view text, unsigned rowMs, unsigned level)
{
    const auto raster = rasterize(text);
    static const auto bandPeriods = makeBandPeriods();
    std::map<unsigned, TonePeriod> periods;
    double peak = 1;
    for (const auto mask : raster) {
        auto [period, inserted] = periods.try_emplace(mask);
        if (!inserted || mask == 0) {
            continue;
        }
        for (unsigned band = 0; band < bands; ++band) {
            if (mask & (1u << band)) {
                for (unsigned i = 0; i < periodSamples; ++i) {
                    period->second[i] += bandPeriods[band][i];
                }
            }
        }
        for (const double value : period->second) {
            peak = std::max(peak, std::abs(value));
        }
    }

    // One scale for the whole transmission preserves relative stroke brightness.
    const double scale = (32767.0 * level / 100.0) / peak;
    std::array<double, rampSamples> ramp{};
    for (unsigned i = 0; i < rampSamples; ++i) {
        ramp[i] = .5 - .5 * std::cos(pi * i / rampSamples);
    }

    const auto rowSamples = rowMs * sampleRate / 1000;
    std::vector<std::uint8_t> pcm(2 * (raster.size() * rowSamples + pauseMs * sampleRate / 1000));
    for (std::size_t row = 0; row < raster.size(); ++row) {
        if (raster[row] == 0) {
            continue;
        }
        const auto& period = periods.at(raster[row]);
        for (unsigned i = 0; i < rowSamples; ++i) {
            const auto edge = std::min(i, rowSamples - 1 - i);
            const auto envelope = edge < rampSamples ? ramp[edge] : 1.0;
            const auto bits = static_cast<std::uint16_t>(
                std::lround(scale * envelope * period[i % periodSamples]));
            const auto offset = 2 * (row * rowSamples + i);
            pcm[offset] = static_cast<std::uint8_t>(bits);
            pcm[offset + 1] = static_cast<std::uint8_t>(bits >> 8);
        }
    }
    return pcm;
}

} // namespace kmwaterfalltext::detail
