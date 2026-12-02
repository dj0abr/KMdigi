#pragma once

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

// Exactly one producer and one consumer. Indices wrap as unsigned integers.
class SampleQueue {
public:
    void prepare(std::uint32_t minimumCapacity);
    std::uint32_t size() const noexcept;
    std::uint32_t push(const float* source, std::uint32_t count) noexcept;
    std::uint32_t pop(float* destination, std::uint32_t count, std::uint32_t* first = nullptr) noexcept;
    void discard() noexcept;

private:
    static_assert(std::atomic<std::uint32_t>::is_always_lock_free);
    std::vector<float> samples_;
    std::uint32_t mask_ = 0;
    std::atomic<std::uint32_t> read_{0};
    std::atomic<std::uint32_t> write_{0};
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
    SampleQueue& queue() noexcept { return queue_; }
    AudioTime captureTime(std::uint32_t frame) const noexcept;
    const char* captureName() const noexcept { return device_.capture.name; }

private:
    static void transfer(ma_device*, void*, const void*, ma_uint32) noexcept;
    static void notify(const ma_device_notification*) noexcept;
    void play(float* output, ma_uint32 count) noexcept;
    void capture(const float* input, ma_uint32 count) noexcept;

    ma_device device_{};
    SampleQueue queue_;
    ScheduledOutput* scheduled_;
    const std::atomic<int>* gain_;
    std::atomic<std::uint32_t> captureVersion_{0};
    std::atomic<std::uint32_t> capturedFrames_{0};
    std::atomic<std::int64_t> captureNanos_{0};
    std::uint32_t prefill_ = 0;
    bool primed_ = false; // Used only by the playback callback.
    std::atomic<bool> stopped_{false};
};

} // namespace kmaudio::detail
