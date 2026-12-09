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
        queue_.prepare(std::max(rate / 2, std::uint32_t{1024}),
                       direction == ma_device_type_capture ? rate : 0);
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
        self.queue_.push(static_cast<const float*>(input), count, std::chrono::system_clock::now());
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

bool AudioDevice::playbackPending() const noexcept
{
    // A callback that has just emptied the queue publishes its deadline before clearing rendering_.
    return queue_.size() != 0 || rendering_.load() ||
        outputEnd_.load() > std::chrono::steady_clock::now().time_since_epoch().count();
}

void AudioDevice::play(float* output, ma_uint32 count) noexcept
{
    rendering_.store(true);
    ma_uint32 rendered = 0;
    if (scheduled_ && scheduled_->enabled.load(std::memory_order_relaxed)) {
        queue_.discard();
        primed_ = false;
        // The callback fills the next device period. Backend latency is an estimate.
        const auto first = std::chrono::system_clock::now() +
            framesToTime(device_.playback.internalPeriodSizeInFrames, sampleRate());
        rendered = scheduled_->render(output, count, sampleRate(), first, gain_->load(std::memory_order_relaxed));
    } else {
        if (!primed_) {
            primed_ = draining_.load(std::memory_order_relaxed) || queue_.size() >= std::max(prefill_, count);
        }
        rendered = primed_ ? queue_.pop(output, count) : 0;
        primed_ = primed_ && rendered == count;
        std::fill(output + rendered, output + count, 0.0f);
    }

    if (rendered) {
        // Allow a full backend buffer plus the rendered part of this callback to reach the output.
        const auto& playback = device_.playback;
        const auto buffer = static_cast<std::int64_t>(playback.internalPeriodSizeInFrames)
            * std::max(1u, playback.internalPeriods);
        const auto rate = playback.internalSampleRate ? playback.internalSampleRate : sampleRate();
        const auto end = std::chrono::steady_clock::now() +
            framesToTime(buffer, rate) + framesToTime(rendered, sampleRate());
        const auto ticks = std::chrono::duration_cast<std::chrono::steady_clock::duration>(
            end.time_since_epoch()).count();
        outputEnd_.store(std::max(outputEnd_.load(std::memory_order_relaxed), ticks));
    }
    rendering_.store(false);
}

} // namespace kmaudio::detail
