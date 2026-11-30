#pragma once

namespace kmaudio {

enum class SpectrumResolution { standard = 0, narrowband = 1, waterfallText = 2 };

constexpr bool defaultSpectrumAveraging(SpectrumResolution resolution)
{
    return resolution != SpectrumResolution::waterfallText;
}

namespace wire {

inline constexpr int sampleRate = 12'000;
inline constexpr int defaultCapturePort = 47'120;
inline constexpr int defaultPlaybackPort = 47'121;
inline constexpr int controlPort = 47'126;
inline constexpr int guiPort = 47'127;
inline constexpr int defaultDevice = 0;
inline constexpr int disabledDevice = -1;
inline constexpr int maxPlaybackLevel = 250;

inline constexpr char controlPrefix[] = "KMA1 ";
inline constexpr int maxRequestBytes = 512;
inline constexpr int maxReplyBytes = 32'768;

} // namespace wire
} // namespace kmaudio
