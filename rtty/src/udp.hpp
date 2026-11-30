#pragma once

#ifdef _WIN32
#include <winsock2.h>
#else
#include <netinet/in.h>
#endif

#include <chrono>
#include <cstdint>

namespace kmrtty::detail {

class SocketRuntime {
public:
    SocketRuntime();
    ~SocketRuntime();
    SocketRuntime(const SocketRuntime&) = delete;
    SocketRuntime& operator=(const SocketRuntime&) = delete;
};

class UdpSocket {
public:
    enum class Mode { listen, send };

    UdpSocket(int port, Mode mode, int destination = 0);
    ~UdpSocket();
    UdpSocket(const UdpSocket&) = delete;
    UdpSocket& operator=(const UdpSocket&) = delete;

    int localPort() const;
    bool waitReadable(std::chrono::milliseconds timeout) const;
    int receive(std::uint8_t* data, int capacity, int sourcePort = 0) const;
    bool send(const void* data, int size) const noexcept;

private:
    void close() noexcept;

#ifdef _WIN32
    SOCKET socket_;
#else
    int socket_;
#endif
    sockaddr_in address_{};
};

} // namespace kmrtty::detail
