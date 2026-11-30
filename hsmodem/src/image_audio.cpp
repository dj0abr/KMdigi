// SPDX-License-Identifier: GPL-3.0-or-later
#include "image_audio.hpp"
#include <algorithm>
#include <utility>
namespace kmhsmodem::detail {
ImageAudio::ImageAudio(ImageTransmission transmission)
    : transmission_(std::move(transmission)), source_(transmission_.frames, transmission_.modulation), modulator_(transmission_.modulation) {}
std::size_t ImageAudio::render(float* output, std::size_t capacity, float gain) {
    const auto at = rendered_;
    const auto count = std::min(capacity, frames() - at);
    const auto fadeStart = frames() - sampleRateHz() / 200;
    const auto normal = at < fadeStart ? std::min(count, fadeStart - at) : 0;
    modulator_.render(output, normal, source_, gain);
    if (count > normal) modulator_.render(output + normal, count - normal, source_, 0);
    rendered_ += count;
    return count;
}
}
