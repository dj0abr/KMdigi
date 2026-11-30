#pragma once

#include <KMsstv/SstvProtocol.hpp>
#include <KMsstv/export.hpp>

#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>

namespace kmsstv {

// Use one control thread per instance. Audio and image data travel over IPv4 loopback.
class KMSSTV_EXPORT SstvInterface {
public:
    static constexpr int sampleRate = 12'000;
    static constexpr int defaultCapturePort = 47'120;
    static constexpr int defaultPlaybackPort = 47'121;
    static constexpr int defaultImagePort = wire::guiPort;

    SstvInterface();
    ~SstvInterface();
    SstvInterface(const SstvInterface&) = delete;
    SstvInterface& operator=(const SstvInterface&) = delete;

    // Configure while stopped. Audio capture sends here, audio playback listens there.
    void setUdpPorts(int captureListen, int playbackDestination, int imageDestination);
    void setImageUdpPort(int imageDestination);
    void setEventUdpPort(int destination, std::uint32_t session);

    // Starts both workers and binds the capture port before returning. May throw.
    void start();
    // Binds the fixed UDP control port. Use UDP to enable and control the modem,
    // then destroy the instance to join its threads.
    void startUdpControl();
    void stop() noexcept;
    // Disabling joins both workers and releases the capture port before returning.
    void setEnabled(bool enabled);
    bool isRunning() const noexcept;
    std::string lastError() const;

    // Loads PNG, JPEG or BMP, fits it into 320x256 and stores it for the next TX.
    // On failure the previously loaded image is retained.
    void setImageFile(const std::filesystem::path& file);
    void setTxMode(Mode mode);
    // Requires a loaded image and running workers. RX continues during transmission.
    void startTransmission();
    // Queue a file for preparation and transmission by the TX worker.
    void startTransmission(const std::filesystem::path& file, Mode mode);
    void stopTransmission() noexcept;
    bool isTransmitting() const;

private:
    class Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace kmsstv
