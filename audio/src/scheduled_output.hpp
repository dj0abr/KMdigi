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
    PlaybackProgress progress() const noexcept;
    std::uint32_t render(float* output, std::uint32_t count, std::uint32_t rate,
                AudioTime first, int gain) noexcept;

    std::atomic<bool> enabled{false};

private:
    void setProgress(PlaybackProgress progress) noexcept;

    std::mutex mutex_;
    PlaybackWindow window_{};
    PlaybackProgress progress_{};
    std::vector<float> waveform_;
    std::size_t cursor_ = 0;
    AudioTime end_{};
    std::chrono::steady_clock::time_point cutoff_{};

    static_assert(std::atomic<std::uint64_t>::is_always_lock_free);
    static_assert(std::atomic<PlaybackProgress::State>::is_always_lock_free);
    static_assert(std::atomic<AudioTime::duration::rep>::is_always_lock_free);

    std::atomic<std::uint64_t> progressVersion_{0};
    std::atomic<std::uint64_t> publishedId_{0};
    std::atomic<PlaybackProgress::State> publishedState_{PlaybackProgress::State::idle};
    std::atomic<AudioTime::duration::rep> publishedFirstSample_{0};
};

} // namespace kmaudio::detail
