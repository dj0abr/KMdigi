#pragma once

#include <KMkgstv/KgstvProtocol.hpp>
#include <KMkgstv/export.hpp>

#include <cstdint>
#include <memory>
#include <string>

namespace kmkgstv {

// Control the instance from a single application thread. Audio and images use IPv4 loopback.
class KMKGSTV_EXPORT KgstvInterface {
public:
    static constexpr int sampleRate = 12'000;
    static constexpr int defaultCapturePort = 47'120;
    static constexpr int defaultImagePort = wire::guiPort;

    KgstvInterface();
    ~KgstvInterface();
    KgstvInterface(const KgstvInterface&) = delete;
    KgstvInterface& operator=(const KgstvInterface&) = delete;

    // Configure while stopped. Automatic detects MSK or 4L-FSK per frame.
    void setMode(Mode mode);
    void setUdpPorts(int captureListen, int imageDestination);
    void setImageUdpPort(int imageDestination);

    // Start waits for the audio socket to bind and raises an exception on failure.
    void start();
    // Binds the fixed UDP control port. Configure PCM and modulation using UDP commands.
    void startUdpControl();
    void stop() noexcept;
    // Disabling joins the worker and releases the capture port before returning.
    void setEnabled(bool enabled);
    bool isRunning() const noexcept;
    std::string lastError() const;

private:
    class Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace kmkgstv
