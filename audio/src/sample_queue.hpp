#pragma once

#include <KMaudio/KMaudio.hpp>

#include <atomic>
#include <cstdint>
#include <vector>

namespace kmaudio::detail {

// Exactly one producer and one consumer. Indices wrap as unsigned integers.
class SampleQueue {
public:
    struct CaptureTiming {
        AudioTime first{};
        bool discontinuity = false;
    };

    // A nonzero capture rate enables timestamps for the input frames.
    void prepare(std::uint32_t minimumCapacity, std::uint32_t captureRate = 0);
    std::uint32_t size() const noexcept;
    // For capture, end estimates the time immediately after the full input block.
    void push(const float* source, std::uint32_t count, AudioTime end = {}) noexcept;
    // Timed reads end before a capture gap, even if more frames are queued.
    std::uint32_t pop(float* destination, std::uint32_t count, CaptureTiming* timing = nullptr) noexcept;
    void discard() noexcept;

private:
    struct CaptureBlock {
        CaptureTiming timing;
        std::uint32_t count = 0;
    };

    std::uint32_t readCaptureBlocks(std::uint32_t read, std::uint32_t count, CaptureTiming* timing) noexcept;

    static_assert(std::atomic<std::uint32_t>::is_always_lock_free);
    std::vector<float> samples_;
    std::uint32_t mask_ = 0;
    std::atomic<std::uint32_t> read_{0};
    std::atomic<std::uint32_t> write_{0};

    // Each accepted callback records its timing at the first occupied slot.
    std::vector<CaptureBlock> captureBlocks_;
    std::uint32_t captureRate_ = 0;
    bool captureGap_ = false; // Producer only.
    CaptureBlock readingBlock_; // Consumer copies it before releasing any slots.
    std::uint32_t blockOffset_ = 0;
};

} // namespace kmaudio::detail
