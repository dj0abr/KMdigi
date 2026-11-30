#pragma once

#ifdef _WIN32
#include <winsock2.h>
#else
#include <netinet/in.h>
#endif

#include <chrono>
#include <cstdint>

namespace kmsstv::detail {

class SocketRuntime {
public:
    SocketRuntime();
    ~SocketRuntime();
    SocketRuntime(const SocketRuntime&) = delete;
    SocketRuntime& operator=(const SocketRuntime&) = delete;
};

class UdpSocket {
public:
    enum class Direction { receive, send };

    UdpSocket(int port, Direction direction, int destination = 0);
    ~UdpSocket();
    UdpSocket(const UdpSocket&) = delete;
    UdpSocket& operator=(const UdpSocket&) = delete;

    int localPort() const;
    bool waitReadable(std::chrono::milliseconds timeout) const;
    // Negative if no packet was available, zero for empty or oversized datagrams.
    int receive(std::uint8_t* bytes, int capacity, int sourcePort = 0) const;
    void send(const void* bytes, int size) const;

private:
    void close() noexcept;

#ifdef _WIN32
    SOCKET socket_;
#else
    int socket_;
#endif
    sockaddr_in address_{};
};

} // namespace kmsstv::detail
