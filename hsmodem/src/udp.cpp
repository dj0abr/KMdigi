#include "udp.hpp"

#ifndef _WIN32
#include <cerrno>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

#include <stdexcept>
#include <string>

namespace kmhsmodem::detail {
namespace {

#ifdef _WIN32
int socketError() { return WSAGetLastError(); }
constexpr int interrupted = WSAEINTR;
bool wouldBlock(int code) { return code == WSAEWOULDBLOCK; }
constexpr int overflow = WSAENOBUFS;
#else
int socketError() { return errno; }
constexpr int interrupted = EINTR;
bool wouldBlock(int code) { return code == EAGAIN || code == EWOULDBLOCK; }
constexpr int overflow = ENOBUFS;
#endif

std::runtime_error udpError(const std::string& operation, int code)
{
    return std::runtime_error(operation + " (UDP " + std::to_string(code) + ")");
}

} // namespace

SocketRuntime::SocketRuntime()
{
#ifdef _WIN32
    WSADATA data{};
    const auto error = WSAStartup(MAKEWORD(2, 2), &data);
    if (error != 0) {
        throw udpError("Initialize Winsock", error);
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
    fd_ = WSASocketW(AF_INET, SOCK_DGRAM, IPPROTO_UDP, nullptr, 0, WSA_FLAG_NO_HANDLE_INHERIT);
    if (fd_ == INVALID_SOCKET) {
#else
    fd_ = ::socket(AF_INET, SOCK_DGRAM | SOCK_NONBLOCK | SOCK_CLOEXEC, IPPROTO_UDP);
    if (fd_ < 0) {
#endif
        throw udpError("Open socket", socketError());
    }
    try {
#ifdef _WIN32
        u_long nonblocking = 1;
        if (ioctlsocket(fd_, FIONBIO, &nonblocking) != 0) {
            throw udpError("Set nonblocking socket", socketError());
        }
#endif
        address_.sin_family = AF_INET;
        address_.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        address_.sin_port = htons(static_cast<std::uint16_t>(port));
        if (direction == Direction::listen) {
#ifdef _WIN32
            const int exclusive = 1;
            if (setsockopt(fd_, SOL_SOCKET, SO_EXCLUSIVEADDRUSE,
                           reinterpret_cast<const char*>(&exclusive), sizeof(exclusive)) != 0) {
                throw udpError("Set exclusive socket", socketError());
            }
#endif
            const int capacity = 256 * 1024;
            setsockopt(fd_, SOL_SOCKET, SO_RCVBUF, reinterpret_cast<const char*>(&capacity),
                       sizeof(capacity));
            if (::bind(fd_, reinterpret_cast<const sockaddr*>(&address_), sizeof(address_)) != 0) {
                throw udpError("Bind 127.0.0.1:" + std::to_string(port), socketError());
            }
        }
        if (destination) {
            address_.sin_port = htons(static_cast<std::uint16_t>(destination));
        }
    } catch (...) {
        close();
        throw;
    }
}

UdpSocket::~UdpSocket() { close(); }

void UdpSocket::close() noexcept
{
#ifdef _WIN32
    closesocket(fd_);
#else
    ::close(fd_);
#endif
}

std::uint16_t UdpSocket::localPort() const
{
    sockaddr_in local{};
#ifdef _WIN32
    int length = sizeof(local);
#else
    socklen_t length = sizeof(local);
#endif
    if (::getsockname(fd_, reinterpret_cast<sockaddr*>(&local), &length) != 0) {
        throw udpError("Read local UDP port", socketError());
    }
    return ntohs(local.sin_port);
}

bool UdpSocket::wait(std::chrono::milliseconds timeout) const
{
#ifdef _WIN32
    fd_set sockets;
    FD_ZERO(&sockets);
    FD_SET(fd_, &sockets);
    timeval delta{static_cast<long>(timeout.count() / 1000),
                  static_cast<long>(timeout.count() % 1000 * 1000)};
    const int ready = ::select(0, &sockets, nullptr, nullptr, &delta);
#else
    pollfd socket{fd_, POLLIN, 0};
    const int ready = ::poll(&socket, 1, static_cast<int>(timeout.count()));
    if (ready > 0 && (socket.revents & (POLLERR | POLLNVAL | POLLHUP))) {
        throw std::runtime_error("UDP audio socket is no longer readable");
    }
#endif
    if (ready < 0 && socketError() != interrupted) {
        throw udpError("Wait for data", socketError());
    }
    return ready > 0;
}

int UdpSocket::read(std::uint8_t* data, int capacity, int sourcePort) const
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
        const auto size = ::recvfrom(fd_, reinterpret_cast<char*>(data), capacity, flags,
                                     reinterpret_cast<sockaddr*>(&source), &length);
        if (size >= 0) {
            if (sourcePort && (source.sin_addr.s_addr != htonl(INADDR_LOOPBACK) ||
                               ntohs(source.sin_port) != sourcePort)) {
                return 0;
            }
            return size <= capacity ? static_cast<int>(size) : 0;
        }
        const auto code = socketError();
#ifdef _WIN32
        if (code == WSAEMSGSIZE) {
            return 0;
        }
#endif
        if (wouldBlock(code)) {
            return -1;
        }
        if (code != interrupted) {
            throw udpError("Receive datagram", code);
        }
    }
}

void UdpSocket::write(const void* data, std::size_t bytes) const
{
    for (;;) {
        const auto size = ::sendto(fd_, static_cast<const char*>(data), static_cast<int>(bytes), 0,
                                   reinterpret_cast<const sockaddr*>(&address_), sizeof(address_));
        if (size == static_cast<decltype(+size)>(bytes)) {
            return;
        }
        if (size >= 0) {
            throw std::runtime_error("UDP sent a truncated datagram");
        }
        const auto code = socketError();
        if (wouldBlock(code) || code == overflow) {
            return;
        }
        if (code != interrupted) {
            throw udpError("Send datagram", code);
        }
    }
}

} // namespace kmhsmodem::detail
