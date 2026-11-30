#include "udp.hpp"

#ifndef _WIN32
#include <cerrno>
#include <sys/socket.h>
#include <unistd.h>
#endif

#include <stdexcept>
#include <string>

namespace kmaudio::detail {
namespace {

std::runtime_error socketError(const std::string& operation, int error)
{
    return std::runtime_error(operation + " (socket error " + std::to_string(error) + ")");
}

#ifdef _WIN32
int lastSocketError() { return WSAGetLastError(); }
#else
int lastSocketError() { return errno; }
#endif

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

UdpSocket::UdpSocket(int port, bool listener, int destination)
{
#ifdef _WIN32
    socket_ = WSASocketW(AF_INET, SOCK_DGRAM, IPPROTO_UDP, nullptr, 0, WSA_FLAG_NO_HANDLE_INHERIT);
    if (socket_ == INVALID_SOCKET) {
        throw socketError("Open UDP socket", lastSocketError());
    }
#else
    socket_ = ::socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC | SOCK_NONBLOCK, IPPROTO_UDP);
    if (socket_ < 0) {
        throw socketError("Open UDP socket", lastSocketError());
    }
#endif

    try {
#ifdef _WIN32
        u_long enabled = 1;
        if (ioctlsocket(socket_, FIONBIO, &enabled) != 0) {
            throw socketError("Set UDP socket to nonblocking mode", lastSocketError());
        }
        if (listener) {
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
        if (listener && ::bind(socket_, reinterpret_cast<const sockaddr*>(&address_),
                               sizeof(address_)) != 0) {
            const auto error = lastSocketError();
            throw socketError("Bind loopback UDP port " + std::to_string(port), error);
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

void UdpSocket::send(const std::uint8_t* data, int size) const noexcept
{
    ::sendto(socket_, reinterpret_cast<const char*>(data), size, 0,
             reinterpret_cast<const sockaddr*>(&address_), sizeof(address_));
}

int UdpSocket::receive(std::uint8_t* data, int capacity, std::uint16_t* sourcePort) const
{
    for (;;) {
        sockaddr_in source{};
#ifdef _WIN32
        int addressLength = sizeof(source);
#else
        socklen_t addressLength = sizeof(source);
#endif
        const auto size = ::recvfrom(socket_, reinterpret_cast<char*>(data), capacity, 0,
                                     reinterpret_cast<sockaddr*>(&source), &addressLength);
        if (size >= 0) {
            if (sourcePort) {
                if (source.sin_addr.s_addr != htonl(INADDR_LOOPBACK)) {
                    return 0;
                }
                *sourcePort = ntohs(source.sin_port);
            }
            return static_cast<int>(size);
        }
        const auto error = lastSocketError();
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
        throw socketError("Receive loopback UDP datagram", error);
    }
}

} // namespace kmaudio::detail
