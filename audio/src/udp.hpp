#pragma once

#ifdef _WIN32
#include <winsock2.h>
#else
#include <netinet/in.h>
#endif

#include <cstdint>

namespace kmaudio::detail {

class SocketRuntime {
public:
    SocketRuntime();
    ~SocketRuntime();
    SocketRuntime(const SocketRuntime&) = delete;
    SocketRuntime& operator=(const SocketRuntime&) = delete;
};

class UdpSocket {
public:
    explicit UdpSocket(int port, bool listener, int destination = 0);
    ~UdpSocket();
    UdpSocket(const UdpSocket&) = delete;
    UdpSocket& operator=(const UdpSocket&) = delete;

    void send(const std::uint8_t* data, int size) const noexcept;
    // Returns -1 when no datagram is available and 0 for an empty or oversized datagram.
    int receive(std::uint8_t* data, int capacity, std::uint16_t* sourcePort = nullptr) const;

private:
    void close() noexcept;

#ifdef _WIN32
    SOCKET socket_ = INVALID_SOCKET;
#else
    int socket_ = -1;
#endif
    sockaddr_in address_{};
};

} // namespace kmaudio::detail
