#include "udp.hpp"

#ifndef _WIN32
#include <cerrno>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

#include <stdexcept>
#include <string>

namespace kmsstv::detail {
namespace {

#ifdef _WIN32
int socketErrorCode() { return WSAGetLastError(); }
#else
int socketErrorCode() { return errno; }
#endif

std::runtime_error socketError(const std::string& operation, int code = socketErrorCode())
{
    return std::runtime_error(operation + " (UDP " + std::to_string(code) + ")");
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

UdpSocket::UdpSocket(int port, Direction direction, int destination)
{
#ifdef _WIN32
    socket_ = WSASocketW(AF_INET, SOCK_DGRAM, IPPROTO_UDP, nullptr, 0, WSA_FLAG_NO_HANDLE_INHERIT);
    if (socket_ == INVALID_SOCKET) {
        throw socketError("Open UDP socket");
    }
#else
    socket_ = ::socket(AF_INET, SOCK_DGRAM | SOCK_NONBLOCK | SOCK_CLOEXEC, IPPROTO_UDP);
    if (socket_ < 0) {
        throw socketError("Open UDP socket");
    }
#endif
    try {
#ifdef _WIN32
        u_long nonblocking = 1;
        if (ioctlsocket(socket_, FIONBIO, &nonblocking) != 0) {
            throw socketError("Set UDP nonblocking mode");
        }
        const int exclusive = 1;
        if (direction == Direction::receive &&
            setsockopt(socket_, SOL_SOCKET, SO_EXCLUSIVEADDRUSE,
                       reinterpret_cast<const char*>(&exclusive), sizeof(exclusive)) != 0) {
            throw socketError("Set exclusive UDP bind");
        }
#endif
        address_.sin_family = AF_INET;
        address_.sin_port = htons(static_cast<std::uint16_t>(port));
        address_.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        if (direction == Direction::receive &&
            ::bind(socket_, reinterpret_cast<const sockaddr*>(&address_), sizeof(address_)) != 0) {
            throw socketError("Bind UDP port " + std::to_string(port));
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
    sockaddr_in bound{};
#ifdef _WIN32
    int size = sizeof(bound);
#else
    socklen_t size = sizeof(bound);
#endif
    if (getsockname(socket_, reinterpret_cast<sockaddr*>(&bound), &size) != 0) {
        throw socketError("Read local UDP port");
    }
    return ntohs(bound.sin_port);
}

bool UdpSocket::waitReadable(std::chrono::milliseconds timeout) const
{
#ifdef _WIN32
    fd_set readSet;
    FD_ZERO(&readSet);
    FD_SET(socket_, &readSet);
    timeval interval{static_cast<long>(timeout.count() / 1000),
                     static_cast<long>(timeout.count() % 1000 * 1000)};
    const int result = ::select(0, &readSet, nullptr, nullptr, &interval);
    if (result < 0 && socketErrorCode() == WSAEINTR) {
        return false;
    }
#else
    pollfd descriptor{socket_, POLLIN, 0};
    const int result = ::poll(&descriptor, 1, static_cast<int>(timeout.count()));
    if (result < 0 && socketErrorCode() == EINTR) {
        return false;
    }
#endif
    if (result < 0) {
        throw socketError("Wait for UDP data");
    }
    return result > 0;
}

int UdpSocket::receive(std::uint8_t* bytes, int capacity, int sourcePort) const
{
    for (;;) {
        sockaddr_in source{};
#ifdef _WIN32
        int length = sizeof(source);
        constexpr int flags = 0;
#else
        socklen_t length = sizeof(source);
        constexpr int flags = MSG_TRUNC;
#endif
        const auto size = ::recvfrom(socket_, reinterpret_cast<char*>(bytes), capacity, flags,
                                     reinterpret_cast<sockaddr*>(&source), &length);
        if (size >= 0) {
            if (sourcePort && (source.sin_addr.s_addr != htonl(INADDR_LOOPBACK) ||
                               ntohs(source.sin_port) != sourcePort)) {
                return 0;
            }
            return size <= capacity ? static_cast<int>(size) : 0;
        }
        const auto code = socketErrorCode();
#ifdef _WIN32
        if (code == WSAEMSGSIZE) {
            return 0;
        }
        if (code == WSAEWOULDBLOCK) {
            return -1;
        }
        if (code == WSAEINTR) {
            continue;
        }
#else
        if (code == EAGAIN || code == EWOULDBLOCK) {
            return -1;
        }
        if (code == EINTR) {
            continue;
        }
#endif
        throw socketError("Receive UDP datagram", code);
    }
}

void UdpSocket::send(const void* bytes, int size) const
{
    for (;;) {
        const auto count = ::sendto(socket_, static_cast<const char*>(bytes), size, 0,
                                    reinterpret_cast<const sockaddr*>(&address_), sizeof(address_));
        if (count == size) {
            return;
        }
        const auto code = socketErrorCode();
#ifdef _WIN32
        if (code == WSAEWOULDBLOCK || code == WSAENOBUFS) {
            return;
        }
        if (code == WSAEINTR) {
            continue;
        }
#else
        if (code == EAGAIN || code == EWOULDBLOCK || code == ENOBUFS) {
            return;
        }
        if (code == EINTR) {
            continue;
        }
#endif
        throw socketError("Send UDP datagram to port " + std::to_string(ntohs(address_.sin_port)), code);
    }
}

} // namespace kmsstv::detail
