#include "audio_device.hpp"

#include <algorithm>
#include <stdexcept>

namespace kmaudio::detail {
namespace {

void checkAudio(ma_result result, const char* operation)
{
    if (result != MA_SUCCESS) {
        throw std::runtime_error(std::string(operation) + ": " + ma_result_description(result));
    }
}

std::vector<Device> describeDevices(const ma_device_info* info, ma_uint32 count,
                                    std::vector<ma_device_id>& ids)
{
    std::vector<Device> result;
    result.reserve(count);
    for (ma_uint32 i = 0; i < count; ++i) {
        const auto existing = std::find_if(ids.begin(), ids.end(), [&](const auto& id) {
            return ma_device_id_equal(&id, &info[i].id);
        });
        auto id = static_cast<DeviceId>(existing - ids.begin()) + 1;
        if (existing == ids.end()) {
            ids.push_back(info[i].id);
        }
        result.push_back({id, info[i].name, info[i].isDefault != MA_FALSE});
    }
    return result;
}

} // namespace

AudioContext::AudioContext()
{
    checkAudio(ma_context_init(nullptr, 0, nullptr, &context_), "Initialize audio backend");
}

AudioContext::~AudioContext()
{
    ma_context_uninit(&context_);
}

Devices AudioContext::devices()
{
    ma_device_info* capture = nullptr;
    ma_device_info* playback = nullptr;
    ma_uint32 captureCount = 0;
    ma_uint32 playbackCount = 0;
    checkAudio(ma_context_get_devices(&context_, &playback, &playbackCount, &capture, &captureCount),
               "List audio devices");
    return {describeDevices(capture, captureCount, captureIds_),
            describeDevices(playback, playbackCount, playbackIds_)};
}

const ma_device_id* AudioContext::nativeId(DeviceId id, ma_device_type direction) const
{
    if (id == AudioInterface::defaultDevice) {
        return nullptr;
    }
    const auto& ids = direction == ma_device_type_capture ? captureIds_ : playbackIds_;
    if (id < 1 || static_cast<std::size_t>(id) > ids.size()) {
        throw std::invalid_argument(direction == ma_device_type_capture
                                        ? "Unknown capture device ID" : "Unknown playback device ID");
    }
    return &ids[static_cast<std::size_t>(id - 1)];
}

void SampleQueue::prepare(std::uint32_t minimumCapacity)
{
    std::uint32_t capacity = 1;
    while (capacity < minimumCapacity) {
        capacity *= 2;
    }
    samples_.resize(capacity);
    mask_ = capacity - 1;
}

std::uint32_t SampleQueue::size() const noexcept
{
    return write_.load(std::memory_order_acquire) - read_.load(std::memory_order_acquire);
}

std::uint32_t SampleQueue::push(const float* source, std::uint32_t count) noexcept
{
    const auto write = write_.load(std::memory_order_relaxed);
    const auto read = read_.load(std::memory_order_acquire);
    count = std::min(count, mask_ + 1 - (write - read));
    const auto offset = write & mask_;
    const auto first = std::min(count, mask_ + 1 - offset);
    std::copy_n(source, first, samples_.data() + offset);
    std::copy_n(source + first, count - first, samples_.data());
    write_.store(write + count, std::memory_order_release);
    return write + count;
}

void SampleQueue::discard() noexcept
{
    read_.store(write_.load(std::memory_order_acquire), std::memory_order_release);
}

std::uint32_t SampleQueue::pop(float* destination, std::uint32_t count, std::uint32_t* firstFrame) noexcept
{
    const auto read = read_.load(std::memory_order_relaxed);
    const auto write = write_.load(std::memory_order_acquire);
    if (firstFrame) *firstFrame = read;
    count = std::min(count, write - read);
    const auto offset = read & mask_;
    const auto first = std::min(count, mask_ + 1 - offset);
    std::copy_n(samples_.data() + offset, first, destination);
    std::copy_n(samples_.data(), count - first, destination + first);
    read_.store(read + count, std::memory_order_release);
    return count;
}

AudioDevice::AudioDevice(AudioContext& context, ma_device_type direction, DeviceId id,
                         ScheduledOutput* scheduled, const std::atomic<int>* gain)
    : scheduled_(scheduled), gain_(gain)
{
    auto config = ma_device_config_init(direction);
    const auto configure = [&](auto& params) {
        params.pDeviceID = context.nativeId(id, direction);
        params.format = ma_format_f32;
        params.channels = 1;
    };
    if (direction == ma_device_type_capture) {
        configure(config.capture);
    } else {
        configure(config.playback);
        // A float playback endpoint can attenuate later in the audio graph.
        config.noClip = MA_TRUE;
    }
    config.sampleRate = 0; // Use each device's native rate.
    config.periodSizeInMilliseconds = 10;
    config.noFixedSizedCallback = MA_TRUE;
    config.dataCallback = transfer;
    config.notificationCallback = notify;
    config.pUserData = this;
    checkAudio(ma_device_init(context.get(), &config, &device_),
               direction == ma_device_type_capture ? "Open capture device" : "Open playback device");

    try {
        const auto rate = sampleRate();
        if (rate == 0 || rate > 768'000) {
            throw std::runtime_error("Unsupported audio device sample rate");
        }
        queue_.prepare(std::max(rate / 2, std::uint32_t{1024}));
        prefill_ = rate * 60 / 1000;
    } catch (...) {
        ma_device_uninit(&device_);
        throw;
    }
}

AudioDevice::~AudioDevice()
{
    ma_device_uninit(&device_);
}

void AudioDevice::start()
{
    checkAudio(ma_device_start(&device_), device_.type == ma_device_type_capture
                                             ? "Start capture device" : "Start playback device");
}

void AudioDevice::transfer(ma_device* device, void* output, const void* input,
                           ma_uint32 count) noexcept
{
    auto& self = *static_cast<AudioDevice*>(device->pUserData);
    if (input) {
        self.capture(static_cast<const float*>(input), count);
    }
    if (output) {
        self.play(static_cast<float*>(output), count);
    }
}

void AudioDevice::notify(const ma_device_notification* event) noexcept
{
    if (event->type == ma_device_notification_type_stopped) {
        auto& self = *static_cast<AudioDevice*>(event->pDevice->pUserData);
        self.stopped_.store(true, std::memory_order_relaxed);
    }
}

void AudioDevice::capture(const float* input, ma_uint32 count) noexcept
{
    const auto now = std::chrono::system_clock::now();
    captureVersion_.fetch_add(1, std::memory_order_acq_rel);
    const auto previous = capturedFrames_.load(std::memory_order_relaxed);
    const auto next = queue_.push(input, count);
    const auto accepted = next - previous;
    const auto end = now - framesToTime(count - accepted, sampleRate());
    capturedFrames_.store(next, std::memory_order_relaxed);
    captureNanos_.store(std::chrono::duration_cast<std::chrono::nanoseconds>(
                            end.time_since_epoch()).count(), std::memory_order_relaxed);
    captureVersion_.fetch_add(1, std::memory_order_release);
}

AudioTime AudioDevice::captureTime(std::uint32_t frame) const noexcept
{
    for (int attempt = 0; attempt < 4; ++attempt) {
        const auto version = captureVersion_.load(std::memory_order_acquire);
        if (version & 1) continue;
        const auto end = capturedFrames_.load(std::memory_order_relaxed);
        const auto nanos = captureNanos_.load(std::memory_order_relaxed);
        if (nanos != 0 && version == captureVersion_.load(std::memory_order_acquire)) {
            const auto time = AudioTime(std::chrono::duration_cast<AudioTime::duration>(
                std::chrono::nanoseconds(nanos)));
            return time + framesToTime(static_cast<std::int32_t>(frame - end), sampleRate());
        }
    }
    return {};
}

void AudioDevice::play(float* output, ma_uint32 count) noexcept
{
    if (scheduled_ && scheduled_->enabled.load(std::memory_order_relaxed)) {
        queue_.discard();
        primed_ = false;
        // The callback fills the next device period. Backend latency is an estimate.
        const auto first = std::chrono::system_clock::now() +
            framesToTime(device_.playback.internalPeriodSizeInFrames, sampleRate());
        scheduled_->render(output, count, sampleRate(), first, gain_->load(std::memory_order_relaxed));
        return;
    }
    if (!primed_) {
        primed_ = queue_.size() >= std::max(prefill_, count);
    }
    const auto read = primed_ ? queue_.pop(output, count) : 0;
    primed_ = primed_ && read == count;
    std::fill(output + read, output + count, 0.0f);
}

} // namespace kmaudio::detail
