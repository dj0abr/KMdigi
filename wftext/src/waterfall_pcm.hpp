// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <KMaudio/AudioProtocol.hpp>

#include <cstdint>
#include <string_view>
#include <vector>

namespace kmwaterfalltext::detail {

inline constexpr int audioPacketMs = 10;
inline constexpr int audioPacketBytes = kmaudio::wire::sampleRate * audioPacketMs / 1000 * 2;

// Renders packet-aligned signed 16-bit little-endian PCM for KMaudio.
std::vector<std::uint8_t> renderPcm(std::string_view text, unsigned rowMs, unsigned level);

} // namespace kmwaterfalltext::detail
