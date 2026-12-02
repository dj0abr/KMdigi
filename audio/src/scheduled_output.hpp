#pragma once

#include <KMaudio/KMaudio.hpp>

#include <atomic>
#include <mutex>

namespace kmaudio::detail {

inline AudioTime::duration framesToTime(std::int64_t frames, std::uint32_t rate)
{
    return std::chrono::duration_cast<AudioTime::duration>(
        std::chrono::nanoseconds(frames * 1'000'000'000 / rate));
}

// Only the audio callback advances the waveform. The control thread prepares
// and installs it, with no resampling or allocation in the callback.
class ScheduledOutput {
public:
    bool queue(PlaybackWindow window, std::vector<float> samples);
    void cancel();
    PlaybackProgress progress() const;
    void render(float* output, std::uint32_t count, std::uint32_t rate,
                AudioTime first, int gain) noexcept;

    std::atomic<bool> enabled{false};

private:
    mutable std::mutex mutex_;
    PlaybackWindow window_{};
    PlaybackProgress progress_{};
    std::vector<float> waveform_;
    std::size_t cursor_ = 0;
    AudioTime end_{};
    std::chrono::steady_clock::time_point cutoff_{};
};

} // namespace kmaudio::detail
