#pragma once

#include <KMhsmodem/HsmodemProtocol.hpp>
#include <KMhsmodem/export.hpp>

#include <memory>
#include <string>

namespace kmhsmodem {

// Call from one application thread. Operational commands and data use IPv4 loopback.
class KMHSMODEM_EXPORT HsmodemInterface {
public:
    static constexpr int sampleRate = wire::sampleRate;

    HsmodemInterface();
    ~HsmodemInterface();
    HsmodemInterface(const HsmodemInterface&) = delete;
    HsmodemInterface& operator=(const HsmodemInterface&) = delete;

    // Waits for the worker to bind the control port. Throws on startup failure.
    void startUdpControl();
    // Use the caller's bound loopback port for both commands and replies.
    void startUdpControl(std::uint16_t guiPort);
    // Pass 0 to allocate a control port. Returns the port the worker has bound.
    std::uint16_t startUdpControl(std::uint16_t guiPort, std::uint16_t controlPort);
    void stop() noexcept;
    bool isRunning() const noexcept; // True while a session is enabled.
    std::string lastError() const;

private:
    class Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace kmhsmodem
