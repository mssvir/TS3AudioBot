// Licensed under the Open Software License v. 3.0.
#ifndef MSSV_TS_UDP_SOCKET_H
#define MSSV_TS_UDP_SOCKET_H
#include "mssv/ts_packet.h"
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <netinet/in.h>
#include <span>
#include <sys/socket.h>
#include <unistd.h>

namespace mssv::ts {
// Linux UDP client for a caller-resolved, explicitly selected peer.
// Kernel-connected UDP filters datagrams from other endpoints, but is NOT
// authentication. No DNS, retries, threads, protocol state or crypto here.
class UdpSocket final {
public:
    enum class State { ok, would_block, invalid, truncated, failed };
    struct Result { State state; std::size_t size = 0; int error = 0; };
    UdpSocket() = default;
    ~UdpSocket() { close(); }
    UdpSocket(const UdpSocket&) = delete;
    UdpSocket& operator=(const UdpSocket&) = delete;
    UdpSocket(UdpSocket&&) = delete;
    UdpSocket& operator=(UdpSocket&&) = delete;
    [[nodiscard]] int fd() const noexcept { return fd_; }

    [[nodiscard]] int open(const sockaddr* peer, socklen_t length) noexcept
    {
        if (fd_ >= 0) return EALREADY;
        if (!peer || length < sizeof(sa_family_t)) return EINVAL;
        const auto family = peer->sa_family;
        if ((family == AF_INET && length != sizeof(sockaddr_in)) ||
            (family == AF_INET6 && length != sizeof(sockaddr_in6)) ||
            (family != AF_INET && family != AF_INET6)) return EINVAL;
        const int s = socket(family, SOCK_DGRAM | SOCK_NONBLOCK | SOCK_CLOEXEC, IPPROTO_UDP);
        if (s < 0) return errno;
        if (connect(s, peer, length) != 0) {
            const int error = errno;
            (void)::close(s);
            return error;
        }
        fd_ = s;
        return 0;
    }
    void close() noexcept
    {
        if (fd_ >= 0) { (void)::close(fd_); fd_ = -1; }
    }

    // Whole datagrams only. Caller chooses the applicable protocol size
    // policy before calling; the larger whisper exception is not truncated.
    [[nodiscard]] Result send(std::span<const std::uint8_t> bytes) noexcept
    {
        if (fd_ < 0 || bytes.empty() || bytes.size() > receive_buffer_limit)
            return {State::invalid, 0, EINVAL};
        const auto n = ::send(fd_, bytes.data(), bytes.size(), MSG_DONTWAIT | MSG_NOSIGNAL);
        if (n < 0) return io_error(errno);
        if (static_cast<std::size_t>(n) != bytes.size()) return {State::failed, 0, EIO};
        return {State::ok, bytes.size(), 0};
    }

    // MSG_TRUNC detects oversized datagrams; never return a partial
    // datagram as successful input. A zero-byte datagram is invalid input.
    [[nodiscard]] Result receive(std::span<std::uint8_t> bytes) noexcept
    {
        if (fd_ < 0 || bytes.empty() || bytes.size() > receive_buffer_limit)
            return {State::invalid, 0, EINVAL};
        iovec iov{bytes.data(), bytes.size()};
        msghdr msg{};
        msg.msg_iov = &iov;
        msg.msg_iovlen = 1;
        const auto n = recvmsg(fd_, &msg, MSG_DONTWAIT | MSG_TRUNC);
        if (n < 0) return io_error(errno);
        if ((msg.msg_flags & MSG_TRUNC) || static_cast<std::size_t>(n) > bytes.size())
            return {State::truncated, 0, EMSGSIZE};
        if (n == 0) return {State::invalid, 0, EPROTO};
        return {State::ok, static_cast<std::size_t>(n), 0};
    }
private:
    static Result io_error(int error) noexcept
    {
        if (error == EAGAIN || error == EWOULDBLOCK || error == EINTR)
            return {State::would_block, 0, error};
        return {State::failed, 0, error};
    }
    int fd_ = -1;
};
} // namespace mssv::ts
#endif
