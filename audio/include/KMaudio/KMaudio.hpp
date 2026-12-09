#pragma once

#include <KMaudio/AudioProtocol.hpp>
#include <KMaudio/export.hpp>

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace kmaudio {

using DeviceId = int;

struct Device {
    DeviceId id;
    std::string name;
    bool isDefault;
};

struct Devices {
    std::vector<Device> capture;
    std::vector<Device> playback;
};

using AudioTime = std::chrono::system_clock::time_point;
using TimedCapture = std::function<void(AudioTime, const std::int16_t*, std::size_t)>;

struct PlaybackWindow {
    std::uint64_t id;
    AudioTime start;
    AudioTime latestStart;
    AudioTime deadline;
};

struct PlaybackProgress {
    enum class State { idle, waiting, playing, completed, failed };
    std::uint64_t id = 0;
    State state = State::idle;
    AudioTime firstSample{};
};

// Create, configure and destroy the interface on the application's control thread.
class KMAUDIO_EXPORT AudioInterface {
public:
    static constexpr DeviceId defaultDevice = wire::defaultDevice;
    static constexpr DeviceId disabledDevice = wire::disabledDevice;
    static constexpr int sampleRate = wire::sampleRate;
    static constexpr int capturePacketSamples = 120;
    static constexpr int maxPlaybackPacketSamples = 600;
    static constexpr int defaultCapturePort = wire::defaultCapturePort;
    static constexpr int defaultPlaybackPort = wire::defaultPlaybackPort;

    AudioInterface();
    ~AudioInterface();

    AudioInterface(const AudioInterface&) = delete;
    AudioInterface& operator=(const AudioInterface&) = delete;

    // Enumerate while stopped. Device IDs are local to this AudioInterface.
    Devices devices();
    // Configure while stopped. At least one direction must be enabled.
    void setDevices(DeviceId capture, DeviceId playback);
    // IPv4 loopback. Capture sends to the first port. Playback binds to the second.
    void setUdpPorts(int captureDestination, int playbackListen);

    // Configure while stopped. Zero disables spectrum UDP messages (the default).
    void setSpectrumUdpPort(int destination);
    // Reset analysis and select its resolution. Datagrams identify this generation.
    std::uint32_t setSpectrumResolution(SpectrumResolution resolution) noexcept;

    // Set a local status destination and session while stopped. Port zero disables events.
    void setStatusUdpPort(int destination, std::uint32_t session);
    // Use playback UDP markers for this modem session. Zero selects standalone playback.
    void setPlaybackSession(std::uint32_t session);
    // Request the current capture device's system mixer level. Results arrive by UDP.
    void setCaptureSystemGain(int percent);

    // Playback starts enabled by default. While disabled, incoming audio is discarded.
    void setPlaybackEnabled(bool enabled);
    // Accept pending playback datagrams and let the output queue drain without prefilling again.
    void finishPlayback();
    // Includes samples queued to the device until the estimated output buffer has played.
    bool playbackPending() const;
    // Linear playback gain, clamped to 0 through wire::maxPlaybackLevel percent.
    void setPlaybackLevel(int percent) noexcept;

    // Linear amplitude of outgoing capture audio, in percent. Default is 100.
    // Can be changed while running. Out-of-range values throw std::invalid_argument.
    void setTransmitLevel(int percent);

    // Record the 12 kHz PCM packets delivered by a running capture device.
    void startRecording(const std::filesystem::path& file);
    void stopRecording();
    // Open a WAV file for the next UDP START_FILE command. An empty path discards it.
    void prepareReplay(const std::filesystem::path& file);

    // In-process audio for UTC-slotted modes. A handler selects scheduled
    // playback and receives 12 kHz PCM on the audio worker with estimated ADC time.
    // Clearing the handler cancels scheduled playback and resumes UDP playback.
    void setTimedAudio(TimedCapture handler);
    bool schedulePlayback(PlaybackWindow window, const std::int16_t* samples, std::size_t count);
    PlaybackProgress playbackProgress() const;
    void cancelScheduledPlayback();

    // Starts the worker and waits for initialization. Throws on startup failure.
    void start();
    // Binds the fixed control port and starts the UDP-controlled worker with audio stopped.
    // Use UDP for configuration and streaming control, then destroy the instance to join the worker.
    void startUdpControl();
    void stop() noexcept;
    bool isRunning() const noexcept;
    // Empty until a failure interrupts a running worker. Cleared at the next start.
    std::string lastError() const;

private:
    class Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace kmaudio
