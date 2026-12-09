#pragma once

#include "sample_queue.hpp"
#include "scheduled_output.hpp"
#include <miniaudio.h>

#include <atomic>
#include <cstdint>
#include <vector>

namespace kmaudio::detail {

class AudioContext {
public:
    AudioContext();
    ~AudioContext();
    AudioContext(const AudioContext&) = delete;
    AudioContext& operator=(const AudioContext&) = delete;

    ma_context* get() noexcept { return &context_; }
    Devices devices();
    const ma_device_id* nativeId(DeviceId id, ma_device_type direction) const;

private:
    ma_context context_{};
    std::vector<ma_device_id> captureIds_;
    std::vector<ma_device_id> playbackIds_;
};

class AudioDevice {
public:
    AudioDevice(AudioContext& context, ma_device_type direction, DeviceId id,
                ScheduledOutput* scheduled = nullptr, const std::atomic<int>* gain = nullptr);
    ~AudioDevice();
    AudioDevice(const AudioDevice&) = delete;
    AudioDevice& operator=(const AudioDevice&) = delete;

    void start();
    std::uint32_t sampleRate() const noexcept { return device_.sampleRate; }
    bool stopped() const noexcept { return stopped_.load(std::memory_order_relaxed); }
    void setDraining(bool draining) noexcept { draining_.store(draining, std::memory_order_relaxed); }
    bool playbackPending() const noexcept;
    SampleQueue& queue() noexcept { return queue_; }
    const char* captureName() const noexcept { return device_.capture.name; }

private:
    static void transfer(ma_device*, void*, const void*, ma_uint32) noexcept;
    static void notify(const ma_device_notification*) noexcept;
    void play(float* output, ma_uint32 count) noexcept;

    ma_device device_{};
    SampleQueue queue_;
    ScheduledOutput* scheduled_;
    const std::atomic<int>* gain_;
    std::uint32_t prefill_ = 0;
    bool primed_ = false; // Used only by the playback callback.
    std::atomic<bool> stopped_{false};
    std::atomic<bool> draining_{false};
    std::atomic<bool> rendering_{false};
    std::atomic<std::chrono::steady_clock::duration::rep> outputEnd_{0};
};

} // namespace kmaudio::detail
