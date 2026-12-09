#include "udp.hpp"
#include "audio_device.hpp"
#include "spectrum.hpp"
#include "capture_gain.hpp"
#include "wave_file.hpp"

#include <lwkit/ModuleEvent.hpp>

#ifndef _WIN32
#include <unistd.h>
#endif

#include <liquid/liquid.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <charconv>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <exception>
#include <future>
#include <limits>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <thread>
#include <type_traits>
#include <utility>

namespace kmaudio {
namespace {

using namespace std::chrono_literals;
using detail::AudioContext;
using detail::AudioDevice;
using detail::ScheduledOutput;
using detail::Spectrum;
using detail::UdpSocket;
using detail::WaveReader;
using detail::WaveWriter;
using lwkit::EventKind;

constexpr int wireRate = AudioInterface::sampleRate;
constexpr int capturePacketSamples = AudioInterface::capturePacketSamples;
constexpr int maxPlaybackPacketSamples = AudioInterface::maxPlaybackPacketSamples;
constexpr auto capturePacketDuration = 1000ms * capturePacketSamples / wireRate;
constexpr int fullLevel = 100;
// Keep playback transitions bounded even if another local process keeps sending.
constexpr int playbackDrainLimit = 1024;
constexpr float driftLimit = 0.005f;

void checkLiquid(int result, const char* operation)
{
    if (result != LIQUID_OK) {
        throw std::runtime_error(operation);
    }
}

resamp_rrrf createResampler(float ratio, float minimumRatio)
{
    // Scale the low-pass filter to the smaller Nyquist limit when downsampling.
    const float bandwidth = std::min(1.0f, minimumRatio);
    const auto delay = static_cast<unsigned int>(std::ceil(18 / bandwidth));
    return resamp_rrrf_create(ratio, delay, 0.46f * bandwidth, 70, 64);
}

using Resampler = std::unique_ptr<std::remove_pointer_t<resamp_rrrf>, decltype(&resamp_rrrf_destroy)>;

struct SpectrumConfiguration {
    std::uint32_t generation;
    std::uint8_t resolution;
    bool averaging;
};

class CaptureOutput {
public:
    CaptureOutput(int capturePort, const UdpSocket* spectrum)
        : socket_(capturePort, false), spectrumOutput_(spectrum)
    {
    }

    void send(const std::uint8_t* pcm, int bytes, AudioTime firstSample,
              SpectrumConfiguration configuration, const TimedCapture& timedCapture)
    {
        socket_.send(pcm, bytes);
        sendTimed(pcm, bytes, firstSample, timedCapture);
        if (spectrumOutput_) {
            sendSpectrum(pcm, bytes, configuration);
        }
    }

    static void sendTimed(const std::uint8_t* pcm, int bytes, AudioTime firstSample,
                          const TimedCapture& timedCapture)
    {
        if (!timedCapture || firstSample == AudioTime{} || bytes == 0) return;
        std::array<std::int16_t, capturePacketSamples> samples;
        for (int i = 0; i < bytes / 2; ++i) {
            const int bits = pcm[2 * i] | (pcm[2 * i + 1] << 8);
            samples[i] = static_cast<std::int16_t>(bits < 32768 ? bits : bits - 65536);
        }
        timedCapture(firstSample, samples.data(), bytes / 2);
    }

private:
    void sendSpectrum(const std::uint8_t* pcm, int bytes, SpectrumConfiguration configuration)
    {
        const auto resolution = static_cast<SpectrumResolution>(configuration.resolution);
        if (!spectrum_ || configuration.generation != spectrumGeneration_) {
            spectrumGeneration_ = configuration.generation;
            const auto traceResolution = resolution == SpectrumResolution::narrowband ?
                SpectrumResolution::standard : resolution;
            spectrum_.emplace(traceResolution, configuration.averaging);
            waterfall_.reset();
            if (resolution == SpectrumResolution::narrowband) {
                waterfall_.emplace(resolution, configuration.averaging);
            }
        }

        spectrum_->consume(pcm, bytes);
        if (waterfall_) {
            waterfall_->consume(pcm, bytes);
        }
        const auto spectrum = spectrum_->takeFrame();
        if (!spectrum.empty()) {
            const auto row = waterfall_ ? waterfall_->takeFrame() : std::vector<float>{};
            detail::encodeSpectrumDatagram(spectrumPacket_, configuration.generation,
                                           resolution, spectrum, row);
            spectrumOutput_->send(spectrumPacket_.data(), static_cast<int>(spectrumPacket_.size()));
        }
    }

    UdpSocket socket_;
    const UdpSocket* spectrumOutput_;
    std::optional<Spectrum> spectrum_;
    std::optional<Spectrum> waterfall_;
    std::vector<std::uint8_t> spectrumPacket_;
    std::uint32_t spectrumGeneration_ = 0;
};

class Capture {
public:
    Capture(AudioContext& audio, DeviceId id)
        : device_(audio, ma_device_type_capture, id),
          ratio_(static_cast<float>(wireRate) / device_.sampleRate()),
          resampler_(createResampler(ratio_, ratio_), resamp_rrrf_destroy),
          converted_(static_cast<std::size_t>(std::ceil(ratio_ * input_.size())) + 8)
    {
        if (!resampler_) {
            throw std::runtime_error("Create LiquidDSP capture resampler");
        }
    }

    void start() { device_.start(); }
    bool stopped() const { return device_.stopped(); }

    const char* name() const noexcept { return device_.captureName(); }

    template<class Send>
    void process(const std::atomic<int>& transmitLevel, const TimedCapture& timedCapture, const Send& send)
    {
        if (!timedCapture) {
            timedEpoch_ = {};
            packetTime_ = {};
        }
        for (int block = 0; block < 4; ++block) {
            detail::SampleQueue::CaptureTiming timing;
            const auto size = device_.queue().pop(input_.data(), input_.size(), timedCapture ? &timing : nullptr);
            if (size == 0) {
                return;
            }
            if (timing.discontinuity) {
                checkLiquid(resamp_rrrf_reset(resampler_.get()), "Reset capture resampler after an overrun");
            }
            if (timedCapture) updateTiming(timing, timedCapture);
            unsigned int produced = 0;
            checkLiquid(resamp_rrrf_execute_block(resampler_.get(), input_.data(), size,
                                                 converted_.data(), &produced),
                        "Resample capture audio");
            for (unsigned int i = 0; i < produced; ++i) {
                if (packetSize_ == timedPacketOffset_) {
                    packetTime_ = timedEpoch_ == AudioTime{} ? AudioTime{} : timedTime(timedFrames_ + i);
                }
                if (packetSize_ == 0) {
                    packetGain_ = static_cast<float>(transmitLevel.load(std::memory_order_relaxed)) /
                                  fullLevel;
                }
                const float sample = std::isfinite(converted_[i]) ? converted_[i] * packetGain_ : 0.0f;
                const auto scaled = std::lround(std::clamp(sample, -1.0f, 1.0f) * 32768.0f);
                const auto pcm = static_cast<std::int16_t>(std::min(scaled, 32767L));
                const auto bits = static_cast<std::uint16_t>(pcm);
                packet_[packetSize_++] = static_cast<std::uint8_t>(bits);
                packet_[packetSize_++] = static_cast<std::uint8_t>(bits >> 8);
                if (packetSize_ == static_cast<int>(packet_.size())) {
                    send(packet_.data(), packetSize_, AudioTime{});
                    sendTimedPacket(timedCapture);
                    packetSize_ = timedPacketOffset_ = 0;
                }
            }
            if (timedEpoch_ != AudioTime{}) timedFrames_ += produced;
        }
    }

private:
    AudioTime timedTime(std::int64_t frame) const
    {
        using Ticks = std::chrono::duration<std::int64_t, std::ratio<1, wireRate>>;
        return timedEpoch_ + std::chrono::duration_cast<AudioTime::duration>(Ticks(frame));
    }

    void sendTimedPacket(const TimedCapture& timedCapture)
    {
        CaptureOutput::sendTimed(packet_.data() + timedPacketOffset_, packetSize_ - timedPacketOffset_,
                                 packetTime_, timedCapture);
    }

    void updateTiming(detail::SampleQueue::CaptureTiming timing, const TimedCapture& timedCapture)
    {
        if (timing.first == AudioTime{}) return;
        const auto delay = std::chrono::duration<double>(
            double(resamp_rrrf_get_delay(resampler_.get())) / device_.sampleRate());
        const auto estimated = timing.first - std::chrono::duration_cast<AudioTime::duration>(delay);
        const auto error = estimated - timedTime(timedFrames_);
        if (timedEpoch_ == AudioTime{} || timing.discontinuity || error > 80ms || error < -80ms) {
            // Deliver the old timed fragment before starting the new UTC segment.
            // The UDP/recording packet still contains all its regular PCM samples.
            sendTimedPacket(timedCapture);
            timedPacketOffset_ = packetSize_;
            timedEpoch_ = estimated;
            timedFrames_ = 0;
        }
    }

    AudioDevice device_;
    float ratio_;
    Resampler resampler_;
    std::array<float, 1024> input_{};
    std::vector<float> converted_;
    std::array<std::uint8_t, capturePacketSamples * 2> packet_{};
    int packetSize_ = 0;
    AudioTime timedEpoch_{};
    AudioTime packetTime_{};
    int timedPacketOffset_ = 0;
    std::int64_t timedFrames_ = 0;
    float packetGain_ = 1.0f;
};

class Playback {
public:
    Playback(AudioContext& audio, DeviceId id, int port, ScheduledOutput& scheduled,
             const std::atomic<int>& gain)
        : socket_(port, true),
          device_(audio, ma_device_type_playback, id, &scheduled, &gain),
          ratio_(static_cast<float>(device_.sampleRate()) / wireRate),
          resampler_(createResampler(ratio_, ratio_ * (1 - driftLimit)), resamp_rrrf_destroy),
          converted_(static_cast<std::size_t>(std::ceil(input_.size() * ratio_ * (1 + driftLimit))) + 8)
    {
        if (!resampler_) {
            throw std::runtime_error("Create LiquidDSP playback resampler");
        }
    }

    void start() { device_.start(); }
    bool stopped() const { return device_.stopped(); }
    bool pending() const { return device_.playbackPending(); }

    void finish()
    {
        sourcePort_ = 0;
        device_.setDraining(true);
    }

    std::uint32_t sampleRate() const { return device_.sampleRate(); }

    void setSession(std::uint32_t session)
    {
        session_ = session;
        sourcePort_ = 0;
    }

    void process(bool enabled, int percent, int packetLimit = 32)
    {
        // Bound the work per iteration so a busy UDP port cannot starve capture.
        for (int packet = 0; packet < packetLimit; ++packet) {
            std::uint16_t sourcePort = 0;
            const int bytes = socket_.receive(packet_.data(), packet_.size(), &sourcePort);
            if (bytes < 0) {
                return;
            }
            if (session_ && bytes == int(lwkit::eventHeaderBytes)) {
                handleMarker(sourcePort, bytes);
            } else if ((session_ ? sourcePort == sourcePort_ && sourcePort_ != 0 : enabled) &&
                       bytes > 0 && bytes % 2 == 0 && bytes <= maxPlaybackPacketSamples * 2) {
                enqueue(bytes / 2, percent);
            }
        }
    }

private:
    void handleMarker(std::uint16_t sourcePort, int bytes)
    {
        lwkit::ModuleEvent event{};
        if (!lwkit::decodeEvent(packet_.data(), bytes, event) || event.session != session_) {
            return;
        }
        if (event.kind == EventKind::txStarted && sourcePort_ == 0) {
            device_.setDraining(false);
            sourcePort_ = sourcePort;
        } else if (sourcePort == sourcePort_ &&
                   (event.kind == EventKind::txFinished || event.kind == EventKind::txAborted)) {
            sourcePort_ = 0;
        }
    }

    void enqueue(int samples, int percent)
    {
        auto& queue = device_.queue();
        const auto rate = device_.sampleRate();
        const auto buffered = queue.size();
        if (buffered >= rate / 5) {
            return;
        }

        // Device clocks can differ even if both report the same nominal sample rate.
        const auto now = std::chrono::steady_clock::now();
        if (now - lastPacket_ > 250ms) {
            checkLiquid(resamp_rrrf_reset(resampler_.get()), "Reset LiquidDSP playback resampler");
            bufferError_ = 0;
        }
        lastPacket_ = now;
        const auto error = 0.060f - static_cast<float>(buffered) / rate;
        const auto weight = 0.02f * samples / capturePacketSamples;
        bufferError_ += weight * (error - bufferError_);
        const auto correction = std::clamp(0.1f * bufferError_, -driftLimit, driftLimit);
        checkLiquid(resamp_rrrf_set_rate(resampler_.get(), ratio_ * (1 + correction)),
                    "Adjust LiquidDSP playback resampler");

        const int basePercent = std::min(percent, fullLevel);
        for (int i = 0; i < samples; ++i) {
            const int bits = packet_[2 * i] | (packet_[2 * i + 1] << 8);
            const int value = bits < 32768 ? bits : bits - 65536;
            const int product = value * basePercent;
            const int scaled = (product + (product >= 0 ? 50 : -50)) / fullLevel;
            input_[i] = static_cast<float>(scaled) / 32768.0f;
        }
        unsigned int produced = 0;
        checkLiquid(resamp_rrrf_execute_block(resampler_.get(), input_.data(), samples,
                                             converted_.data(), &produced),
                    "Resample playback audio");
        if (percent > fullLevel) {
            const float gain = static_cast<float>(percent) / fullLevel;
            for (unsigned i = 0; i < produced; ++i) {
                converted_[i] *= gain;
            }
        } else {
            for (unsigned i = 0; i < produced; ++i) {
                converted_[i] = std::clamp(converted_[i], -1.0f, 1.0f);
            }
        }
        queue.push(converted_.data(), produced);
    }

    UdpSocket socket_;
    AudioDevice device_;
    float ratio_;
    Resampler resampler_;
    std::array<float, maxPlaybackPacketSamples> input_{};
    std::vector<float> converted_;
    std::array<std::uint8_t, maxPlaybackPacketSamples * 2 + 1> packet_{};
    std::chrono::steady_clock::time_point lastPacket_ = std::chrono::steady_clock::now();
    float bufferError_ = 0.0f;
    std::uint32_t session_ = 0;
    std::uint16_t sourcePort_ = 0;
};

std::string_view takeWord(std::string_view& text)
{
    const auto end = text.find(' ');
    const auto word = text.substr(0, end);
    text.remove_prefix(end == text.npos ? text.size() : end + 1);
    return word;
}

template<class T>
bool parseInteger(std::string_view word, T& value)
{
    if (word.empty()) {
        return false;
    }
    const auto end = word.data() + word.size();
    const auto result = std::from_chars(word.data(), end, value);
    return result.ec == std::errc{} && result.ptr == end;
}

std::int64_t number(std::string_view& fields, std::int64_t minimum, std::int64_t maximum)
{
    std::int64_t value;
    if (!parseInteger(takeWord(fields), value) || value < minimum || value > maximum) {
        throw std::invalid_argument("Invalid command argument");
    }
    return value;
}

void endOfCommand(std::string_view fields)
{
    if (!fields.empty()) {
        throw std::invalid_argument("Too many command arguments");
    }
}

constexpr auto maxSession = std::numeric_limits<std::uint32_t>::max();

void appendDevices(std::string& list, char direction, const std::vector<Device>& devices)
{
    for (const auto& device : devices) {
        list += direction;
        list += '\t';
        list += std::to_string(device.id);
        list += '\t';
        for (const auto byte : device.name) {
            switch (byte) {
            case '%': list += "%25"; break;
            case '\t': list += "%09"; break;
            case '\r': list += "%0D"; break;
            case '\n': list += "%0A"; break;
            default: list += byte; break;
            }
        }
        list += '\n';
    }
}

} // namespace

class AudioInterface::Impl {
    enum class PlaybackAction { none, enable, disable, finish, configure };

    struct Stream {
        std::unique_ptr<Playback> playback;
        std::unique_ptr<Capture> capture;
        std::unique_ptr<CaptureOutput> output;
        std::unique_ptr<WaveReader> replay;
        std::chrono::steady_clock::time_point nextReplayPacket{};
        AudioTime nextReplayTime{};
        std::thread gain;
    };

public:
    ~Impl() { stop(); }

    Devices devices()
    {
        const std::lock_guard lock(control_);
        requireStopped();
        return audioContext().devices();
    }

    void setDevices(DeviceId capture, DeviceId playback)
    {
        const std::lock_guard lock(control_);
        requireStopped();
        validateDevices(capture, playback);
        captureId_ = capture;
        playbackId_ = playback;
    }

    void setUdpPorts(int captureDestination, int playbackListen)
    {
        const std::lock_guard lock(control_);
        requireStopped();
        if (captureDestination < 1 || captureDestination > 65535 ||
            playbackListen < 1 || playbackListen > 65535 ||
            captureDestination == playbackListen) {
            throw std::invalid_argument("Use two distinct UDP ports between 1 and 65535");
        }
        if (spectrumPort_ == captureDestination || spectrumPort_ == playbackListen) {
            throw std::invalid_argument("Use a separate UDP port for spectrum data");
        }
        capturePort_ = captureDestination;
        playbackPort_ = playbackListen;
    }

    void setSpectrumUdpPort(int destination)
    {
        const std::lock_guard lock(control_);
        requireStopped();
        if (destination < 0 || destination > 65535 ||
            destination == capturePort_ || destination == playbackPort_) {
            throw std::invalid_argument("Use a separate UDP port for spectrum data, or zero to disable it");
        }
        spectrumPort_ = destination;
    }

    std::uint32_t configureSpectrum(SpectrumResolution resolution, bool averaging) noexcept
    {
        const auto generation = spectrumConfiguration_.load().generation + 1;
        spectrumConfiguration_.store({generation, static_cast<std::uint8_t>(resolution), averaging});
        return generation;
    }

    void setStatusUdpPort(int destination, std::uint32_t session)
    {
        const std::lock_guard lock(control_);
        requireStopped();
        if (destination < 0 || destination > 65535 || (destination && !session)) {
            throw std::invalid_argument("Invalid audio status destination or session");
        }
        statusPort_ = destination;
        statusSession_ = session;
    }

    void setPlaybackSession(std::uint32_t session)
    {
        changePlayback(PlaybackAction::configure, session);
    }

    void setCaptureSystemGain(int percent)
    {
        const std::lock_guard lock(gainControl_);
        if (!gainStopped_) {
            requestedGain_ = std::clamp(percent, 0, fullLevel);
            gainChanged_.notify_one();
        }
    }

    void setPlaybackEnabled(bool enabled)
    {
        changePlayback(enabled ? PlaybackAction::enable : PlaybackAction::disable);
    }

    void finishPlayback() { changePlayback(PlaybackAction::finish); }

    bool playbackPending() const
    {
        const std::lock_guard lock(playbackControl_);
        return playback_ && playback_->pending();
    }

    void setPlaybackLevel(int percent) noexcept
    {
        playbackLevel_.store(std::clamp(percent, 0, wire::maxPlaybackLevel), std::memory_order_relaxed);
    }

    void setTransmitLevel(int percent)
    {
        if (percent < 0 || percent > fullLevel) {
            throw std::invalid_argument("Transmit level must be between 0 and 100 percent");
        }
        transmitLevel_.store(percent, std::memory_order_relaxed);
    }

    void startRecording(const std::filesystem::path& file)
    {
        const std::lock_guard lock(fileMutex_);
        if (!captureReady_ || recording_) {
            throw std::logic_error("Recording requires an active capture device and no current recording");
        }
        recording_ = std::make_unique<WaveWriter>(file);
    }

    void stopRecording()
    {
        std::unique_ptr<WaveWriter> recording;
        {
            const std::lock_guard lock(fileMutex_);
            recording = std::move(recording_);
        }
        if (recording) {
            recording->finish();
        }
    }

    void prepareReplay(const std::filesystem::path& file)
    {
        auto replay = file.empty() ? nullptr : std::make_unique<WaveReader>(file);
        const std::lock_guard lock(fileMutex_);
        preparedReplay_ = std::move(replay);
    }

    void setTimedAudio(TimedCapture handler)
    {
        const std::lock_guard lock(timedCaptureMutex_);
        timedCapture_ = std::move(handler);
        scheduled_.enabled.store(bool(timedCapture_));
        if (!timedCapture_) scheduled_.cancel();
    }

    bool schedulePlayback(PlaybackWindow window, const std::int16_t* samples, std::size_t count)
    {
        const auto rate = playbackRate_.load();
        const auto now = std::chrono::system_clock::now();
        if (!rate || !scheduled_.enabled.load() || !samples || count == 0 || count > 15 * wireRate ||
            window.id == 0 || window.start > window.latestStart || window.latestStart >= window.deadline ||
            now > window.latestStart || window.deadline > now + 20s) return false;

        const auto ratio = static_cast<float>(rate) / wireRate;
        Resampler resampler(createResampler(ratio, ratio), resamp_rrrf_destroy);
        if (!resampler) return false;
        const auto delay = resamp_rrrf_get_delay(resampler.get());
        std::vector<float> input(count + delay);
        std::transform(samples, samples + count, input.begin(), [](auto sample) {
            return sample / 32768.0f;
        });
        std::vector<float> output(static_cast<std::size_t>(std::ceil(input.size() * double(ratio))) + 8);
        unsigned produced = 0;
        checkLiquid(resamp_rrrf_execute_block(resampler.get(), input.data(),
                    static_cast<unsigned>(input.size()), output.data(), &produced),
                    "Resample scheduled playback");
        const auto trim = static_cast<std::size_t>(std::llround(delay * double(ratio)));
        if (trim >= produced) return false;
        output.resize(produced);
        output.erase(output.begin(), output.begin() + trim);
        output.resize(static_cast<std::size_t>(std::llround(count * double(ratio))));
        return scheduled_.queue(window, std::move(output));
    }

    PlaybackProgress playbackProgress() const { return scheduled_.progress(); }
    void cancelScheduledPlayback() { scheduled_.cancel(); }

    void start()
    {
        const std::lock_guard lock(control_);
        if (udpControl_) {
            throw std::logic_error("Start audio with UDP START in UDP control mode");
        }
        if (!isRunning()) {
            audioContext();
            launchWorker(&Impl::runAudio);
        }
    }

    void startUdpControl()
    {
        const std::lock_guard lock(control_);
        if (!udpControl_) {
            requireStopped();
            // The audio backend context must be created and destroyed on the same thread.
            audio_.reset();
            launchWorker(&Impl::runUdp);
            udpControl_ = true;
        }
    }

    void stop() noexcept
    {
        const std::lock_guard lock(control_);
        stopRequested_.store(true);
        if (worker_.joinable()) {
            worker_.join();
        }
        udpControl_ = false;
    }

    bool isRunning() const noexcept { return running_.load(); }

    std::string lastError() const
    {
        const std::lock_guard lock(errorMutex_);
        return lastError_;
    }

private:
    void launchWorker(void (Impl::*run)(std::promise<void>))
    {
        if (worker_.joinable()) {
            worker_.join();
        }
        {
            const std::lock_guard lock(errorMutex_);
            lastError_.clear();
        }
        stopRequested_.store(false);
        std::promise<void> ready;
        auto startup = ready.get_future();
        worker_ = std::thread(run, this, std::move(ready));
        try {
            startup.get();
        } catch (...) {
            worker_.join();
            throw;
        }
    }

    void validateDevices(DeviceId capture, DeviceId playback)
    {
        if (capture == disabledDevice && playback == disabledDevice) {
            throw std::invalid_argument("Enable at least one audio direction");
        }
        if (capture != defaultDevice && capture != disabledDevice) {
            audioContext().nativeId(capture, ma_device_type_capture);
        }
        if (playback != defaultDevice && playback != disabledDevice) {
            audioContext().nativeId(playback, ma_device_type_playback);
        }
    }

    AudioContext& audioContext()
    {
        if (!audio_) {
            audio_ = std::make_unique<AudioContext>();
        }
        return *audio_;
    }

    void requireStopped() const
    {
        if (udpControl_) {
            throw std::logic_error("Configure audio with UDP commands in UDP control mode");
        }
        requireStreamStopped();
    }

    void requireStreamStopped() const
    {
        if (isRunning()) {
            throw std::logic_error("Stop the audio interface before changing its configuration");
        }
    }

    void changePlayback(PlaybackAction action, std::uint32_t session = 0)
    {
        std::unique_lock lock(playbackControl_);
        if (action == PlaybackAction::configure) {
            playbackSession_ = session;
        }
        if (!playback_) {
            if (action != PlaybackAction::configure) {
                playbackEnabled_ = action == PlaybackAction::enable;
            }
            return;
        }
        playbackAction_ = action;
        playbackChanged_.wait(lock, [this] { return playbackAction_ == PlaybackAction::none; });
    }

    void processPlayback(Playback& playback)
    {
        const std::lock_guard lock(playbackControl_);
        const auto percent = playbackLevel_.load(std::memory_order_relaxed);
        if (playbackAction_ != PlaybackAction::none) {
            if (playbackAction_ == PlaybackAction::configure) {
                playback.setSession(playbackSession_);
            } else if (playbackAction_ == PlaybackAction::enable && !playbackEnabled_) {
                playback.process(false, percent, playbackDrainLimit);
            }
            if (playbackAction_ == PlaybackAction::finish) {
                playback.process(playbackEnabled_, percent, playbackDrainLimit);
                playback.finish();
            }
            if (playbackAction_ != PlaybackAction::configure) {
                playbackEnabled_ = playbackAction_ == PlaybackAction::enable;
            }
            playbackAction_ = PlaybackAction::none;
            playbackChanged_.notify_all();
        }
        playback.process(playbackEnabled_, percent);
    }

    void report(const UdpSocket* status, EventKind kind,
                std::string_view text = {}, std::uint32_t value = 0) const
    {
        if (status) {
            lwkit::sendEvent(*status, {kind, statusSession_, value, text});
        }
    }

    void monitorGain(const UdpSocket* status, const std::string& device)
    {
#ifdef _WIN32
        constexpr auto process = 0;
#else
        const auto process = ::getpid();
#endif
        std::unique_lock lock(gainControl_);
        while (!gainStopped_) {
            const auto percent = std::exchange(requestedGain_, std::nullopt);
            lock.unlock();
            try {
                const auto gain = detail::systemCaptureGain(device, process, percent);
                report(status, EventKind::captureGain, gain.device, gain.percent);
            } catch (const std::exception& error) {
                report(status, EventKind::captureGainError, error.what());
            }
            lock.lock();
            gainChanged_.wait_for(lock, 1s, [this] { return gainStopped_ || requestedGain_.has_value(); });
        }
    }

    void openStream(Stream& stream, const UdpSocket* status, const UdpSocket* spectrum)
    {
        if (playbackId_ != disabledDevice) {
            stream.playback = std::make_unique<Playback>(
                audioContext(), playbackId_, playbackPort_, scheduled_, playbackLevel_);
        }
        if (captureId_ != disabledDevice) {
            stream.capture = std::make_unique<Capture>(audioContext(), captureId_);
        }
        if (stream.capture || stream.replay) {
            stream.output = std::make_unique<CaptureOutput>(capturePort_, spectrum);
        }
        if (stream.playback) {
            stream.playback->start();
            playbackRate_.store(stream.playback->sampleRate());
            const std::lock_guard lock(playbackControl_);
            stream.playback->setSession(playbackSession_);
            playback_ = stream.playback.get();
        }
        if (stream.capture) {
            stream.capture->start();
            {
                const std::lock_guard lock(fileMutex_);
                captureReady_ = true;
            }
            if (status) {
                const std::lock_guard lock(gainControl_);
                requestedGain_.reset();
                gainStopped_ = false;
                const std::string name = captureId_ == defaultDevice ? "" : stream.capture->name();
                stream.gain = std::thread([this, status, name] { monitorGain(status, name); });
            }
        }
        running_.store(true);
        report(status, EventKind::ready);
    }

    void closeStream(Stream& stream, const UdpSocket* status)
    {
        {
            const std::lock_guard lock(fileMutex_);
            captureReady_ = false;
        }
        try {
            stopRecording();
        } catch (const std::exception& error) {
            report(status, EventKind::recordingFailed, error.what());
        }
        {
            const std::lock_guard lock(gainControl_);
            gainStopped_ = true;
            gainChanged_.notify_one();
        }
        if (stream.gain.joinable()) {
            stream.gain.join();
        }
        playbackRate_.store(0);
        scheduled_.cancel();
        {
            const std::lock_guard lock(playbackControl_);
            playback_ = nullptr;
            playbackAction_ = PlaybackAction::none;
            playbackChanged_.notify_all();
        }
        stream = {};
        running_.store(false);
    }

    void writeRecording(const std::uint8_t* pcm, int bytes, const UdpSocket* status)
    {
        const std::lock_guard lock(fileMutex_);
        if (recording_) {
            try {
                recording_->write(pcm, bytes);
            } catch (const std::exception& error) {
                recording_.reset();
                report(status, EventKind::recordingFailed, error.what());
            }
        }
    }

    template<class Send>
    void processReplay(Stream& stream, const UdpSocket* status, const Send& send)
    {
        const auto now = std::chrono::steady_clock::now();
        if (stream.nextReplayTime == AudioTime{}) {
            stream.nextReplayPacket = now;
            stream.nextReplayTime = std::chrono::system_clock::now();
        }
        // Use the sample clock, independent of system time changes and worker wakeup jitter.
        std::array<std::uint8_t, capturePacketSamples * 2> pcm;
        for (int i = 0; i < 4 && now >= stream.nextReplayPacket; ++i) {
            if (stream.replay->finished()) {
                stream.replay.reset();
                report(status, EventKind::replayFinished);
                return;
            }
            int bytes;
            try {
                bytes = static_cast<int>(stream.replay->read(pcm.data(), pcm.size()));
            } catch (const std::exception& error) {
                stream.replay.reset();
                report(status, EventKind::replayFinished, error.what());
                return;
            }
            send(pcm.data(), bytes, stream.nextReplayTime);
            stream.nextReplayPacket += capturePacketDuration;
            stream.nextReplayTime += capturePacketDuration;
        }
    }

    void processStream(Stream& stream, const UdpSocket* status)
    {
        if (stream.capture || stream.replay) {
            TimedCapture handler;
            {
                const std::lock_guard lock(timedCaptureMutex_);
                handler = timedCapture_;
            }
            const auto configuration = spectrumConfiguration_.load();
            const auto send = [&](const std::uint8_t* pcm, int bytes, AudioTime firstSample) {
                if (stream.capture) {
                    writeRecording(pcm, bytes, status);
                }
                stream.output->send(pcm, bytes, firstSample, configuration, handler);
            };
            if (stream.capture) {
                if (stream.capture->stopped()) {
                    throw std::runtime_error("Capture device stopped");
                }
                stream.capture->process(transmitLevel_, handler, send);
            } else {
                processReplay(stream, status, send);
            }
        }
        if (stream.playback) {
            if (stream.playback->stopped()) {
                throw std::runtime_error("Playback device stopped");
            }
            processPlayback(*stream.playback);
        }
    }

    void workerError(const UdpSocket* status, bool initialized, std::promise<void>& ready,
                     const std::exception& error)
    {
        report(status, EventKind::failed, error.what());
        if (initialized) {
            const std::lock_guard lock(errorMutex_);
            lastError_ = error.what();
        } else {
            ready.set_exception(std::current_exception());
        }
    }

    void runAudio(std::promise<void> ready)
    {
        bool initialized = false;
        std::optional<detail::SocketRuntime> network;
        std::optional<UdpSocket> status;
        std::optional<UdpSocket> spectrum;
        Stream stream;
        try {
            network.emplace();
            if (statusPort_) {
                status.emplace(statusPort_, false);
            }
            if (spectrumPort_ && captureId_ != disabledDevice) {
                spectrum.emplace(spectrumPort_, false);
            }
            openStream(stream, status ? &*status : nullptr, spectrum ? &*spectrum : nullptr);
            ready.set_value();
            initialized = true;
            while (!stopRequested_.load()) {
                processStream(stream, status ? &*status : nullptr);
                std::this_thread::sleep_for(2ms);
            }
        } catch (const std::exception& error) {
            workerError(status ? &*status : nullptr, initialized, ready, error);
        }
        closeStream(stream, status ? &*status : nullptr);
    }

    std::string executeCommand(Stream& stream, const UdpSocket& control,
                               std::string_view command, std::string_view fields)
    {
        if (command == "DEVICES") {
            endOfCommand(fields);
            requireStreamStopped();
            const auto devices = audioContext().devices();
            std::string list;
            appendDevices(list, 'C', devices.capture);
            appendDevices(list, 'P', devices.playback);
            return list;
        }
        if (command == "CHECK" || command == "START" || command == "START_FILE") {
            requireStreamStopped();
            constexpr auto maxDeviceId = std::numeric_limits<DeviceId>::max();
            const auto capture = static_cast<DeviceId>(number(fields, disabledDevice, maxDeviceId));
            const auto playback = static_cast<DeviceId>(number(fields, disabledDevice, maxDeviceId));
            if (command == "CHECK") {
                endOfCommand(fields);
                validateDevices(capture, playback);
                return {};
            }

            const auto pcmOut = static_cast<int>(number(fields, 1, 65535));
            const auto pcmIn = static_cast<int>(number(fields, 1, 65535));
            const auto session = static_cast<std::uint32_t>(number(fields, 1, maxSession));
            const auto modemSession = static_cast<std::uint32_t>(number(fields, 0, maxSession));
            const auto resolution = static_cast<SpectrumResolution>(
                number(fields, 0, static_cast<int>(SpectrumResolution::waterfallText)));
            const auto playbackLevel = static_cast<int>(number(fields, 0, wire::maxPlaybackLevel));
            const bool averaging = fields.empty() ? defaultSpectrumAveraging(resolution) :
                number(fields, 0, 1) != 0;
            endOfCommand(fields);
            if (pcmOut == pcmIn || pcmOut == wire::guiPort || pcmIn == wire::guiPort ||
                pcmOut == wire::controlPort || pcmIn == wire::controlPort) {
                throw std::invalid_argument("Use separate UDP ports for audio and GUI data");
            }
            if (command == "START_FILE") {
                if (capture != disabledDevice || playback != disabledDevice) {
                    throw std::invalid_argument("Disable audio devices before WAV replay");
                }
                const std::lock_guard lock(fileMutex_);
                if (!preparedReplay_) {
                    throw std::logic_error("Open a WAV file before replay");
                }
                stream.replay = std::move(preparedReplay_);
            } else {
                validateDevices(capture, playback);
            }

            captureId_ = capture;
            playbackId_ = playback;
            capturePort_ = pcmOut;
            playbackPort_ = pcmIn;
            statusSession_ = session;
            setPlaybackSession(modemSession);
            const auto generation = configureSpectrum(resolution, averaging);
            setPlaybackLevel(playbackLevel);
            try {
                openStream(stream, &control, &control);
            } catch (...) {
                closeStream(stream, &control);
                throw;
            }
            return std::to_string(generation);
        }
        if (command == "MODE" || command == "SPECTRUM") {
            const auto modemSession = command == "MODE" ?
                static_cast<std::uint32_t>(number(fields, 0, maxSession)) : 0;
            const auto resolution = static_cast<SpectrumResolution>(
                number(fields, 0, static_cast<int>(SpectrumResolution::waterfallText)));
            const bool averaging = fields.empty() ? defaultSpectrumAveraging(resolution) :
                number(fields, 0, 1) != 0;
            endOfCommand(fields);
            if (!isRunning()) {
                throw std::logic_error("Start audio before changing mode");
            }
            if (command == "MODE" && stream.playback) {
                stream.playback->setSession(modemSession);
            }
            return std::to_string(configureSpectrum(resolution, averaging));
        }
        if (command == "LEVEL" || command == "GAIN") {
            const auto maxLevel = command == "LEVEL" ? wire::maxPlaybackLevel : fullLevel;
            const auto percent = static_cast<int>(number(fields, 0, maxLevel));
            endOfCommand(fields);
            if (command == "LEVEL") {
                setPlaybackLevel(percent);
            } else {
                if (!stream.capture) {
                    throw std::logic_error("Start capture before setting its gain");
                }
                setCaptureSystemGain(percent);
            }
            return {};
        }
        if (command == "STOP") {
            endOfCommand(fields);
            closeStream(stream, &control);
            return {};
        }
        throw std::invalid_argument("Unknown audio command");
    }

    void processCommands(Stream& stream, const UdpSocket& control, std::uint32_t& lastId,
                         std::string& reply)
    {
        // Limit each batch so control traffic cannot starve audio processing.
        std::array<std::uint8_t, wire::maxRequestBytes + 1> buffer;
        for (int i = 0; i < 16; ++i) {
            std::uint16_t source = 0;
            const auto size = control.receive(buffer.data(), static_cast<int>(buffer.size()), &source);
            if (size < 0) {
                return;
            }
            if (source != wire::guiPort || size == 0 || size > wire::maxRequestBytes) {
                continue;
            }
            std::string_view fields(reinterpret_cast<const char*>(buffer.data()), size);
            std::uint32_t id;
            if (takeWord(fields) != "KMA1" || !parseInteger(takeWord(fields), id) ||
                id == 0 || id < lastId) {
                continue;
            }
            if (id != lastId) {
                const auto command = takeWord(fields);
                const auto prefix = wire::controlPrefix + std::to_string(id);
                try {
                    const auto payload = executeCommand(stream, control, command, fields);
                    reply = prefix + " OK";
                    if (!payload.empty()) {
                        reply += '\n' + payload;
                    }
                    if (reply.size() > wire::maxReplyBytes) {
                        throw std::runtime_error("Audio reply exceeds UDP size limit");
                    }
                } catch (const std::exception& error) {
                    reply = prefix + " ERR\n" + error.what();
                    if (reply.size() > wire::maxReplyBytes) {
                        reply = prefix + " ERR\nAudio error exceeds UDP size limit";
                    }
                }
                lastId = id;
            }
            control.send(reinterpret_cast<const std::uint8_t*>(reply.data()),
                         static_cast<int>(reply.size()));
        }
    }

    void runUdp(std::promise<void> ready)
    {
        bool initialized = false;
        std::optional<detail::SocketRuntime> network;
        std::optional<UdpSocket> control;
        Stream stream;
        try {
            network.emplace();
            control.emplace(wire::controlPort, true, wire::guiPort);
            ready.set_value();
            initialized = true;
            std::uint32_t lastId = 0;
            std::string reply;
            while (!stopRequested_.load()) {
                processCommands(stream, *control, lastId, reply);
                try {
                    processStream(stream, &*control);
                } catch (const std::exception& error) {
                    report(&*control, EventKind::failed, error.what());
                    closeStream(stream, &*control);
                }
                std::this_thread::sleep_for(isRunning() ? 2ms : 10ms);
            }
        } catch (const std::exception& error) {
            workerError(control && isRunning() ? &*control : nullptr, initialized, ready, error);
        }
        closeStream(stream, control ? &*control : nullptr);
        audio_.reset();
    }

    std::mutex control_;
    bool udpControl_ = false;
    std::unique_ptr<AudioContext> audio_;
    DeviceId captureId_ = defaultDevice;
    DeviceId playbackId_ = defaultDevice;
    int capturePort_ = defaultCapturePort;
    int playbackPort_ = defaultPlaybackPort;
    int spectrumPort_ = 0;
    int statusPort_ = 0;
    std::uint32_t statusSession_ = 0;
    std::mutex gainControl_;
    std::condition_variable gainChanged_;
    std::optional<int> requestedGain_;
    bool gainStopped_ = true;
    std::atomic<SpectrumConfiguration> spectrumConfiguration_{{0, 0, true}};
    std::atomic<int> transmitLevel_{fullLevel};
    std::mutex fileMutex_;
    bool captureReady_ = false;
    std::unique_ptr<WaveWriter> recording_;
    std::unique_ptr<WaveReader> preparedReplay_;
    std::mutex timedCaptureMutex_;
    TimedCapture timedCapture_;
    ScheduledOutput scheduled_;
    std::atomic<std::uint32_t> playbackRate_{0};
    std::atomic<int> playbackLevel_{fullLevel};
    mutable std::mutex playbackControl_;
    std::condition_variable playbackChanged_;
    PlaybackAction playbackAction_ = PlaybackAction::none;
    Playback* playback_ = nullptr;
    bool playbackEnabled_ = true;
    std::uint32_t playbackSession_ = 0;
    std::atomic<bool> running_{false};
    std::atomic<bool> stopRequested_{false};
    mutable std::mutex errorMutex_;
    std::string lastError_;
    std::thread worker_;
};

AudioInterface::AudioInterface() : impl_(std::make_unique<Impl>()) {}
AudioInterface::~AudioInterface() = default;

Devices AudioInterface::devices() { return impl_->devices(); }
void AudioInterface::setDevices(DeviceId capture, DeviceId playback) { impl_->setDevices(capture, playback); }
void AudioInterface::setUdpPorts(int captureDestination, int playbackListen)
{
    impl_->setUdpPorts(captureDestination, playbackListen);
}
void AudioInterface::setSpectrumUdpPort(int destination) { impl_->setSpectrumUdpPort(destination); }
std::uint32_t AudioInterface::setSpectrumResolution(SpectrumResolution resolution) noexcept
{
    return impl_->configureSpectrum(resolution, defaultSpectrumAveraging(resolution));
}
void AudioInterface::setStatusUdpPort(int destination, std::uint32_t session)
{
    impl_->setStatusUdpPort(destination, session);
}
void AudioInterface::setPlaybackSession(std::uint32_t session) { impl_->setPlaybackSession(session); }
void AudioInterface::setCaptureSystemGain(int percent) { impl_->setCaptureSystemGain(percent); }
void AudioInterface::setPlaybackEnabled(bool enabled) { impl_->setPlaybackEnabled(enabled); }
void AudioInterface::finishPlayback() { impl_->finishPlayback(); }
bool AudioInterface::playbackPending() const { return impl_->playbackPending(); }
void AudioInterface::setPlaybackLevel(int percent) noexcept { impl_->setPlaybackLevel(percent); }
void AudioInterface::setTransmitLevel(int percent) { impl_->setTransmitLevel(percent); }
void AudioInterface::startRecording(const std::filesystem::path& file) { impl_->startRecording(file); }
void AudioInterface::stopRecording() { impl_->stopRecording(); }
void AudioInterface::prepareReplay(const std::filesystem::path& file) { impl_->prepareReplay(file); }
void AudioInterface::setTimedAudio(TimedCapture handler) { impl_->setTimedAudio(std::move(handler)); }
bool AudioInterface::schedulePlayback(PlaybackWindow window, const std::int16_t* samples, std::size_t count)
{
    return impl_->schedulePlayback(window, samples, count);
}
PlaybackProgress AudioInterface::playbackProgress() const { return impl_->playbackProgress(); }
void AudioInterface::cancelScheduledPlayback() { impl_->cancelScheduledPlayback(); }
void AudioInterface::start() { impl_->start(); }
void AudioInterface::startUdpControl() { impl_->startUdpControl(); }
void AudioInterface::stop() noexcept { impl_->stop(); }
bool AudioInterface::isRunning() const noexcept { return impl_->isRunning(); }
std::string AudioInterface::lastError() const { return impl_->lastError(); }

} // namespace kmaudio
