#pragma once

#include <chrono>
#include <cstddef>
#include <cstdint>

#ifdef _WIN32
#include <winsock2.h>
#else
#include <netinet/in.h>
#endif

namespace kmhsmodem::detail {

class SocketRuntime {
public:
    SocketRuntime();
    ~SocketRuntime();
    SocketRuntime(const SocketRuntime&) = delete;
    SocketRuntime& operator=(const SocketRuntime&) = delete;
};

class UdpSocket {
public:
    enum class Direction { listen, send };
    UdpSocket(int port, Direction direction, int destination = 0);
    ~UdpSocket();
    UdpSocket(const UdpSocket&) = delete;
    UdpSocket& operator=(const UdpSocket&) = delete;

    std::uint16_t localPort() const;
    bool wait(std::chrono::milliseconds timeout) const;
    // -1 for no data, 0 for a truncated or empty datagram.
    int read(std::uint8_t* data, int capacity, int sourcePort = 0) const;
    void write(const void* data, std::size_t bytes) const;

private:
    void close() noexcept;
#ifdef _WIN32
    SOCKET fd_ = INVALID_SOCKET;
#else
    int fd_ = -1;
#endif
    sockaddr_in address_{};
};

} // namespace kmhsmodem::detail
