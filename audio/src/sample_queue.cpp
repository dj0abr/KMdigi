#include "sample_queue.hpp"

#include "scheduled_output.hpp"

#include <algorithm>

namespace kmaudio::detail {

void SampleQueue::prepare(std::uint32_t minimumCapacity, std::uint32_t captureRate)
{
    std::uint32_t capacity = 1;
    while (capacity < minimumCapacity) {
        capacity *= 2;
    }
    samples_.resize(capacity);
    mask_ = capacity - 1;
    captureRate_ = captureRate;
    if (captureRate_) captureBlocks_.resize(capacity);
}

std::uint32_t SampleQueue::size() const noexcept
{
    return write_.load(std::memory_order_acquire) - read_.load(std::memory_order_acquire);
}

void SampleQueue::push(const float* source, std::uint32_t count, AudioTime end) noexcept
{
    if (count == 0) return;
    const auto write = write_.load(std::memory_order_relaxed);
    const auto read = read_.load(std::memory_order_acquire);
    const auto accepted = std::min(count, mask_ + 1 - (write - read));
    const auto offset = write & mask_;
    if (captureRate_) {
        if (accepted) {
            captureBlocks_[offset] = {{end - framesToTime(count, captureRate_), captureGap_}, accepted};
        }
        captureGap_ = accepted < count;
    }
    if (!accepted) return;

    const auto first = std::min(accepted, mask_ + 1 - offset);
    std::copy_n(source, first, samples_.data() + offset);
    std::copy_n(source + first, accepted - first, samples_.data());
    write_.store(write + accepted, std::memory_order_release);
}

void SampleQueue::discard() noexcept
{
    blockOffset_ = readingBlock_.count;
    read_.store(write_.load(std::memory_order_acquire), std::memory_order_release);
}

std::uint32_t SampleQueue::readCaptureBlocks(std::uint32_t read, std::uint32_t count,
                                             CaptureTiming* timing) noexcept
{
    std::uint32_t consumed = 0;
    while (consumed < count) {
        if (blockOffset_ == readingBlock_.count) {
            const auto& next = captureBlocks_[(read + consumed) & mask_];
            if (timing && consumed && next.timing.discontinuity) break;
            readingBlock_ = next;
            blockOffset_ = 0;
        }
        if (timing && consumed == 0) {
            *timing = {readingBlock_.timing.first + framesToTime(blockOffset_, captureRate_),
                       readingBlock_.timing.discontinuity && blockOffset_ == 0};
        }
        const auto frames = std::min(count - consumed, readingBlock_.count - blockOffset_);
        blockOffset_ += frames;
        consumed += frames;
    }
    return consumed;
}

std::uint32_t SampleQueue::pop(float* destination, std::uint32_t count, CaptureTiming* timing) noexcept
{
    const auto read = read_.load(std::memory_order_relaxed);
    const auto write = write_.load(std::memory_order_acquire);
    count = std::min(count, write - read);
    if (captureRate_) count = readCaptureBlocks(read, count, timing);

    const auto offset = read & mask_;
    const auto first = std::min(count, mask_ + 1 - offset);
    std::copy_n(samples_.data() + offset, first, destination);
    std::copy_n(samples_.data(), count - first, destination + first);
    read_.store(read + count, std::memory_order_release);
    return count;
}

} // namespace kmaudio::detail
