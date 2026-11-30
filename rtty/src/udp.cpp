#include "udp.hpp"

#ifndef _WIN32
#include <cerrno>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

#include <stdexcept>
#include <string>

namespace kmrtty::detail {
namespace {

#ifdef _WIN32
int lastSocketError() { return WSAGetLastError(); }
#else
int lastSocketError() { return errno; }
#endif

std::runtime_error socketError(const std::string& operation, int error)
{
    return std::runtime_error(operation + " (UDP error " + std::to_string(error) + ")");
}

} // namespace

SocketRuntime::SocketRuntime()
{
#ifdef _WIN32
    WSADATA data{};
    const int result = WSAStartup(MAKEWORD(2, 2), &data);
    if (result != 0) {
        throw socketError("Initialize Winsock", result);
    }
#endif
}

SocketRuntime::~SocketRuntime()
{
#ifdef _WIN32
    WSACleanup();
#endif
}

UdpSocket::UdpSocket(int port, Mode mode, int destination)
{
#ifdef _WIN32
    socket_ = WSASocketW(AF_INET, SOCK_DGRAM, IPPROTO_UDP, nullptr, 0, WSA_FLAG_NO_HANDLE_INHERIT);
    if (socket_ == INVALID_SOCKET) {
        throw socketError("Open UDP socket", lastSocketError());
    }
#else
    socket_ = ::socket(AF_INET, SOCK_DGRAM | SOCK_NONBLOCK | SOCK_CLOEXEC, IPPROTO_UDP);
    if (socket_ < 0) {
        throw socketError("Open UDP socket", lastSocketError());
    }
#endif

    try {
#ifdef _WIN32
        u_long nonblocking = 1;
        if (ioctlsocket(socket_, FIONBIO, &nonblocking) != 0) {
            throw socketError("Set UDP socket to nonblocking mode", lastSocketError());
        }
        if (mode == Mode::listen) {
            const int exclusive = 1;
            if (setsockopt(socket_, SOL_SOCKET, SO_EXCLUSIVEADDRUSE,
                           reinterpret_cast<const char*>(&exclusive), sizeof(exclusive)) != 0) {
                throw socketError("Set exclusive UDP bind", lastSocketError());
            }
        }
#endif
        address_.sin_family = AF_INET;
        address_.sin_port = htons(static_cast<std::uint16_t>(port));
        address_.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        if (mode == Mode::listen && ::bind(socket_, reinterpret_cast<const sockaddr*>(&address_),
                                            sizeof(address_)) != 0) {
            const int error = lastSocketError();
            throw socketError("Bind UDP port " + std::to_string(port), error);
        }
        if (destination) {
            address_.sin_port = htons(static_cast<std::uint16_t>(destination));
        }
    } catch (...) {
        close();
        throw;
    }
}

UdpSocket::~UdpSocket()
{
    close();
}

void UdpSocket::close() noexcept
{
#ifdef _WIN32
    closesocket(socket_);
#else
    ::close(socket_);
#endif
}

int UdpSocket::localPort() const
{
    sockaddr_in socketAddress{};
#ifdef _WIN32
    int length = sizeof(socketAddress);
#else
    socklen_t length = sizeof(socketAddress);
#endif
    if (getsockname(socket_, reinterpret_cast<sockaddr*>(&socketAddress), &length) != 0) {
        throw socketError("Read UDP port", lastSocketError());
    }
    return ntohs(socketAddress.sin_port);
}

bool UdpSocket::waitReadable(std::chrono::milliseconds timeout) const
{
#ifdef _WIN32
    fd_set readable;
    FD_ZERO(&readable);
    FD_SET(socket_, &readable);
    timeval interval{static_cast<long>(timeout.count() / 1000),
                     static_cast<long>((timeout.count() % 1000) * 1000)};
    const int result = ::select(0, &readable, nullptr, nullptr, &interval);
    if (result < 0 && lastSocketError() == WSAEINTR) {
        return false;
    }
#else
    pollfd readable{socket_, POLLIN, 0};
    const int result = ::poll(&readable, 1, static_cast<int>(timeout.count()));
    if (result < 0 && lastSocketError() == EINTR) {
        return false;
    }
#endif
    if (result < 0) {
        throw socketError("Wait for UDP data", lastSocketError());
    }
    return result > 0;
}

int UdpSocket::receive(std::uint8_t* data, int capacity, int sourcePort) const
{
    for (;;) {
        sockaddr_in source{};
#ifdef _WIN32
        int length = sizeof(source);
#else
        socklen_t length = sizeof(source);
#endif
        const auto size = ::recvfrom(socket_, reinterpret_cast<char*>(data), capacity, 0,
                                     reinterpret_cast<sockaddr*>(&source), &length);
        if (size >= 0) {
            if (sourcePort && (source.sin_addr.s_addr != htonl(INADDR_LOOPBACK) ||
                               ntohs(source.sin_port) != sourcePort)) {
                return 0;
            }
            return static_cast<int>(size);
        }
        const int error = lastSocketError();
#ifdef _WIN32
        if (error == WSAEWOULDBLOCK) {
            return -1;
        }
        if (error == WSAEMSGSIZE) {
            return 0;
        }
        if (error == WSAEINTR) {
            continue;
        }
#else
        if (error == EAGAIN || error == EWOULDBLOCK) {
            return -1;
        }
        if (error == EINTR) {
            continue;
        }
#endif
        throw socketError("Receive UDP datagram", error);
    }
}

bool UdpSocket::send(const void* data, int size) const noexcept
{
    return ::sendto(socket_, static_cast<const char*>(data), size, 0,
             reinterpret_cast<const sockaddr*>(&address_), sizeof(address_)) == size;
}

} // namespace kmrtty::detail
