#pragma once

#include <KMrtty/RttyProtocol.hpp>
#include <KMrtty/export.hpp>

#include <cstdint>
#include <memory>
#include <string>

namespace kmrtty {

class KMRTTY_EXPORT RttyInterface {
public:
    static constexpr int sampleRate = 12'000;
    static constexpr int audioPacketSamples = 120;
    static constexpr int maxTextDatagramBytes = wire::maxTextBytes;
    static constexpr int defaultRxAudioPort = 47'120;
    static constexpr int defaultTxAudioPort = 47'121;
    static constexpr int defaultTxTextPort = wire::controlPort;
    static constexpr int defaultRxTextPort = wire::guiPort;

    RttyInterface();
    ~RttyInterface();

    RttyInterface(const RttyInterface&) = delete;
    RttyInterface& operator=(const RttyInterface&) = delete;

    // Configure while stopped. All sockets use IPv4 loopback.
    // RX audio and TX text are listening ports. The other two are destinations.
    void setUdpPorts(int rxAudioListen, int txAudioDestination,
                     int txTextListen, int rxTextDestination);

    // Enable UDP status and explicit TX. Session tags also identify playback markers.
    void setEventUdpPort(int destination, std::uint32_t session);
    void startTransmission();
    void stopTransmission() noexcept;

    // Enables or disables the modem with the configured ports.
    // Disabling waits for both threads to exit and releases their UDP sockets.
    // Enabling throws if initialization fails.
    void setEnabled(bool enabled);

    // Binds both input ports and starts independent RX and TX threads.
    // TX sends ITA2 LTRS frames whenever its text queue is empty.
    // Throws if initialization fails.
    void start();
    // Binds the fixed UDP control port and starts without PCM. Use UDP to enable and control
    // the modem, then destroy the instance to join its threads.
    void startUdpControl();
    void stop() noexcept;
    bool isRunning() const noexcept;
    std::string lastError() const;

private:
    class Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace kmrtty
