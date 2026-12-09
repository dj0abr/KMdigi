#include "scheduled_output.hpp"

#include <algorithm>
#include <utility>

namespace kmaudio::detail {
namespace {

std::size_t timeToFrames(AudioTime::duration duration, std::uint32_t rate)
{
    const auto nanos = std::chrono::duration_cast<std::chrono::nanoseconds>(duration).count();
    return static_cast<std::size_t>((nanos * rate + 999'999'999) / 1'000'000'000);
}

} // namespace

bool ScheduledOutput::queue(PlaybackWindow window, std::vector<float> samples)
{
    const std::lock_guard lock(mutex_);
    const auto now = std::chrono::system_clock::now();
    if (!enabled.load() || samples.empty() || now > window.latestStart ||
        progress_.state == PlaybackProgress::State::waiting ||
        progress_.state == PlaybackProgress::State::playing) return false;

    window_ = window;
    waveform_ = std::move(samples);
    cursor_ = 0;
    end_ = {};
    cutoff_ = std::chrono::steady_clock::now() +
        std::chrono::duration_cast<std::chrono::steady_clock::duration>(window.deadline - now);
    setProgress({window.id, PlaybackProgress::State::waiting});
    return true;
}

void ScheduledOutput::cancel()
{
    const std::lock_guard lock(mutex_);
    waveform_.clear();
    setProgress({});
}

void ScheduledOutput::setProgress(PlaybackProgress progress) noexcept
{
    progress_ = progress;
    // Writers hold mutex_. Sequentially consistent atomics let readers reject
    // a snapshot taken during a publication, when the version is odd or changes.
    progressVersion_.fetch_add(1);
    publishedId_.store(progress.id);
    publishedState_.store(progress.state);
    publishedFirstSample_.store(progress.firstSample.time_since_epoch().count());
    progressVersion_.fetch_add(1);
}

PlaybackProgress ScheduledOutput::progress() const noexcept
{
    for (;;) {
        const auto version = progressVersion_.load();
        if (version & 1) continue;
        const PlaybackProgress snapshot{
            publishedId_.load(), publishedState_.load(),
            AudioTime{AudioTime::duration{publishedFirstSample_.load()}}
        };
        if (version == progressVersion_.load()) return snapshot;
    }
}

std::uint32_t ScheduledOutput::render(float* output, std::uint32_t count, std::uint32_t rate,
                             AudioTime first, int percent) noexcept
{
    std::fill_n(output, count, 0.0f);
    const std::unique_lock lock(mutex_, std::try_to_lock);
    using State = PlaybackProgress::State;
    if (!lock || !enabled.load() ||
        (progress_.state != State::waiting && progress_.state != State::playing)) return 0;

    if (end_ != AudioTime{}) {
        if (first >= end_) setProgress({progress_.id, State::completed, progress_.firstSample});
        return 0;
    }
    const auto limit = std::min(window_.deadline - first,
        std::chrono::duration_cast<AudioTime::duration>(cutoff_ - std::chrono::steady_clock::now()));
    if (limit <= AudioTime::duration::zero()) {
        setProgress({progress_.id, State::failed, progress_.firstSample});
        return 0;
    }
    const auto available = std::min<std::size_t>(count, timeToFrames(limit, rate));
    std::size_t offset = 0;
    if (progress_.state == State::waiting) {
        if (first < window_.start) {
            offset = timeToFrames(window_.start - first, rate);
            if (offset >= available) return 0;
            first += framesToTime(offset, rate);
        }
        if (first > window_.latestStart) {
            setProgress({progress_.id, State::failed});
            return 0;
        }
        cursor_ = std::min(waveform_.size(), timeToFrames(first - window_.start, rate));
        if (cursor_ == waveform_.size()) {
            setProgress({progress_.id, State::failed});
            return 0;
        }
        setProgress({progress_.id, State::playing, first});
    }

    const auto frames = std::min(available - offset, waveform_.size() - cursor_);
    const auto gain = percent / 100.0f;
    std::transform(waveform_.data() + cursor_, waveform_.data() + cursor_ + frames,
                   output + offset, [gain](float x) { return std::clamp(x * gain, -1.0f, 1.0f); });
    cursor_ += frames;
    if (cursor_ == waveform_.size()) end_ = first + framesToTime(frames, rate);
    return frames ? static_cast<std::uint32_t>(offset + frames) : 0;
}

} // namespace kmaudio::detail
