// Licensed under the Open Software License v. 3.0.
#ifndef MSSV_PLAYBACK_TRACK_OWNER_H
#define MSSV_PLAYBACK_TRACK_OWNER_H

#include "mssv/playback_reactor.h"
#include <optional>
#include <utility>

namespace mssv {
// Serialized application boundary. Player and reactor outlive the owner;
// nobody else may attach/detach this player or poll a failed connection.
// No extra thread or queue. Stop/replace are bounded lifecycle operations,
// not reactor ticks. The owner never reuses a retired transport binding.
template<class Player, class Reactor, class Sink>
class PlaybackTrackOwner final {
public:
    using Token = typename Reactor::Token;
    enum class Start { started, busy, decoder_failed, attach_failed, cleanup_failed, retirement_failed };
    enum class Stop { stopped, retirement_failed, cleanup_failed };

    PlaybackTrackOwner(Player& player, Reactor& reactor) noexcept
        : player_(player), reactor_(reactor) {}
    PlaybackTrackOwner(const PlaybackTrackOwner&) = delete;
    PlaybackTrackOwner& operator=(const PlaybackTrackOwner&) = delete;
    ~PlaybackTrackOwner()
    {
        // Explicit stop is required before returning to the polling loop.
        // On unwinding, detach before destroying the borrowed sink address.
        if (token_) (void)reactor_.detach(*token_);
    }

    [[nodiscard]] std::optional<Token> token() const noexcept { return token_; }
    [[nodiscard]] bool blocked() const noexcept { return blocked_; }

    template<class... SinkArgs>
    [[nodiscard]] Start start(const char* executable, const char* const* args,
        std::uint32_t count, std::uint64_t position_ns, SinkArgs&&... sink_args) noexcept
    {
        if (blocked_ || token_) return Start::busy;
        if (player_.start(executable, args, count).status != MSSV_SESSION_STARTED)
            return cleanup_start_failure(Start::decoder_failed);
        sink_.emplace(std::forward<SinkArgs>(sink_args)...);
        token_ = reactor_.attach(player_, *sink_, position_ns);
        if (!token_) {
            sink_.reset();
            return cleanup_start_failure(Start::attach_failed);
        }
        return Start::started;
    }

    [[nodiscard]] bool pause(Token expected) noexcept
    {
        return !blocked_ && token_ == expected && reactor_.pause(expected);
    }
    [[nodiscard]] bool resume(Token expected) noexcept
    {
        return !blocked_ && token_ == expected && reactor_.resume(expected);
    }

    template<class... Event>
    [[nodiscard]] bool notify_after_send(Event&&... event) noexcept
    {
        return !blocked_ && token_ &&
            sink_->notify_after_send(reactor_, *token_, std::forward<Event>(event)...);
    }

    // Administrative stop. Retire staged voice before detaching the sink
    // and stopping the decoder. A failed retirement is a connection-level
    // fault: the caller must close the connection without another poll.
    [[nodiscard]] Stop stop() noexcept
    {
        bool retired = true;
        if (token_) {
            retired = sink_->retire_track(reactor_, *token_);
            if (!retired) {
                blocked_ = true;
                (void)reactor_.detach(*token_);
            }
            token_.reset();
            sink_.reset();
        }
        if (player_.stop(100, 1000) != 0) {
            blocked_ = true;
            return Stop::cleanup_failed;
        }
        return retired ? Stop::stopped : Stop::retirement_failed;
    }

    // Replace or seek only the captured track. Failed retirement/cleanup
    // forbids a replacement; the next attachment always has a new token.
    template<class... SinkArgs>
    [[nodiscard]] Start replace(Token expected, const char* executable,
        const char* const* args, std::uint32_t count, std::uint64_t position_ns,
        SinkArgs&&... sink_args) noexcept
    {
        if (blocked_ || token_ != expected) return Start::busy;
        if (!executable) return Start::decoder_failed;
        switch (stop()) {
        case Stop::retirement_failed: return Start::retirement_failed;
        case Stop::cleanup_failed: return Start::cleanup_failed;
        case Stop::stopped: break;
        }
        return start(executable, args, count, position_ns,
            std::forward<SinkArgs>(sink_args)...);
    }

private:
    Start cleanup_start_failure(Start reason) noexcept
    {
        if (player_.stop(100, 1000) == 0) return reason;
        blocked_ = true;
        return Start::cleanup_failed;
    }

    Player& player_;
    Reactor& reactor_;
    std::optional<Sink> sink_;
    std::optional<Token> token_;
    bool blocked_ = false;
};
} // namespace mssv
#endif
