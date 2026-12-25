// Licensed under the Open Software License v. 3.0.
#ifndef MSSV_PLAYBACK_POLL_DRIVER_H
#define MSSV_PLAYBACK_POLL_DRIVER_H

#include "mssv/playback_reactor.h"
#include <algorithm>
#include <array>
#include <cerrno>
#include <climits>
#include <poll.h>

namespace mssv {
// One blocking wait for the owner thread, independent of lifecycle actions.
// Source and transport fd interests are borrowed only during this call.
// Optional control fd is a readable wake channel owned/drained by the caller.
// The caller supplies the same monotonic time domain used for run_ready().
template<class Reactor>
class PlaybackPollDriver final {
public:
    enum class State { ready, control, interrupted, idle, failed };
    struct Result { State state; int error = 0; };

    [[nodiscard]] Result wait(Reactor& reactor, std::uint64_t now_ns,
                              int control_fd = -1) noexcept
    {
        using Token = typename Reactor::Token;
        struct Entry { Token token{}; bool write = false; bool control = false; };
        std::array<pollfd, Reactor::capacity * 2 + 1> fds{};
        std::array<Entry, Reactor::capacity * 2 + 1> entries{};
        std::size_t count = 0;
        std::optional<std::uint64_t> next;
        bool immediate = false;
        const auto append = [&](int fd, short events, Entry entry) {
            fds[count] = pollfd{fd, events, 0};
            entries[count++] = entry;
        };
        if (control_fd >= 0) append(control_fd, POLLIN, Entry{Token{}, false, true});
        for (std::size_t i = 0; i < Reactor::capacity; ++i) {
            const auto token = reactor.token_at(i);
            if (!token) continue;
            const auto interest = reactor.interest(*token);
            if (!interest) continue;
            if (interest->immediate || (interest->deadline_ns && *interest->deadline_ns <= now_ns))
                immediate = true;
            if (interest->deadline_ns && (!next || *interest->deadline_ns < *next))
                next = interest->deadline_ns;
            if (interest->read_fd >= 0)
                append(interest->read_fd, POLLIN, Entry{*token, false, false});
            if (interest->write_fd >= 0)
                append(interest->write_fd, POLLOUT, Entry{*token, true, false});
        }
        // Match RuntimePoll's independent descriptor contract. Aliasing a
        // control fd or two player interests would route one event to
        // unrelated owners; reject before any notification or blocking.
        for(std::size_t i=0;i<count;++i)
            for(std::size_t j=0;j<i;++j)
                if(fds[i].fd==fds[j].fd)return {State::failed,EINVAL};
        if (count == 0 && !next) return {immediate ? State::ready : State::idle};
        // Even when a player has immediate work, check the control wake
        // channel and other ready fds with timeout zero to avoid starvation.
        int timeout = immediate ? 0 : -1;
        if (!immediate && next) {
            const auto delta = *next - now_ns;
            const auto millis = delta / 1'000'000 + (delta % 1'000'000 != 0 ? 1u : 0u);
            timeout = static_cast<int>(std::min<std::uint64_t>(millis, INT_MAX));
        }
        const int result = poll(fds.data(), static_cast<nfds_t>(count), timeout);
        if (result < 0) return errno == EINTR ? Result{State::interrupted} : Result{State::failed, errno};
        if (result == 0) return {State::ready};
        bool control = false;
        for (std::size_t i = 0; i < count; ++i) {
            const auto events = fds[i].revents;
            if (events == 0) continue;
            const auto entry = entries[i];
            if (entry.control) {
                if (events & (POLLERR | POLLHUP | POLLNVAL)) return {State::failed, EIO};
                control = true;
            } else if (events & POLLNVAL) {
                (void)reactor.notify_io_error(entry.token, fds[i].fd, EBADF);
            } else if (entry.write) {
                if (events & (POLLERR | POLLHUP))
                    (void)reactor.notify_io_error(entry.token, fds[i].fd, EPIPE);
                else if (events & POLLOUT)
                    (void)reactor.notify_writable(entry.token, fds[i].fd);
            } else if (events & (POLLIN | POLLHUP | POLLERR)) {
                // Drain remaining readable bytes before handling EOF.
                (void)reactor.notify_readable(entry.token, fds[i].fd);
            }
        }
        return {control ? State::control : State::ready};
    }
};
} // namespace mssv
#endif
