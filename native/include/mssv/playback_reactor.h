// Licensed under the Open Software License v. 3.0.
#ifndef MSSV_PLAYBACK_REACTOR_H
#define MSSV_PLAYBACK_REACTOR_H

#include "mssv/native_playback_session.h"
#include "mssv/audio_playout_clock.h"
#include <array>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <span>

namespace mssv {
// A transport accepts the entire packet synchronously or none of it.
// would_block must not retain a reference or consume any part of the packet.
// The owner reports readiness using notify_writable, or supplies a stable
// pollable fd while blocked. No reentrant reactor calls from this interface.
class AudioPacketSink {
public:
    enum class Result { accepted, would_block, failed };
    virtual ~AudioPacketSink() = default;
    virtual Result send(std::span<const std::uint8_t> packet) noexcept = 0;
    virtual int writable_fd() const noexcept { return -1; }
};

// Single-owner, fixed-capacity readiness/deadline dispatcher; no worker,
// sleeps, allocation or blocking wait. Player and sink are borrowed and
// must outlive attachment. Owner starts/stops/replaces sources outside
// attachment; detach first (discarding any pending transport packet).
// All calls, including readiness notifications, are serialized by owner.
template<class Player = NativePlaybackSession, std::size_t Capacity = 32>
class PlaybackReactor final {
    static_assert(Capacity > 0 && Capacity <= 256);
public:
    static constexpr std::size_t capacity = Capacity;
    static constexpr std::uint64_t transport_timeout_ns = 3'000'000'000;
    struct Token {
        std::size_t slot = Capacity;
        std::uint64_t generation = 0;
        bool operator==(const Token&) const noexcept = default;
    };
    enum class State { active, paused, blocked, completed, failed, idle };
    struct Interest {
        State state = State::idle;
        bool immediate = false;
        int read_fd = -1;
        int write_fd = -1;
        std::optional<std::uint64_t> deadline_ns;
    };
    struct Outcome {
        State state = State::idle;
        int error = 0;
        typename Player::Step player_step{};
    };
    PlaybackReactor() = default;
    PlaybackReactor(const PlaybackReactor&) = delete;
    PlaybackReactor& operator=(const PlaybackReactor&) = delete;
    PlaybackReactor(PlaybackReactor&&) = delete;
    PlaybackReactor& operator=(PlaybackReactor&&) = delete;

    // Position is the accepted-audio offset for this new attachment (e.g. seek).
    [[nodiscard]] std::optional<Token> attach(Player& player, AudioPacketSink& sink,
                                               std::uint64_t position_ns = 0) noexcept
    {
        for (const auto& slot : slots_)
            if (slot.player == &player || slot.sink == &sink) return std::nullopt;
        if (generation_ == std::numeric_limits<std::uint64_t>::max()) return std::nullopt;
        for (std::size_t i = 0; i < Capacity; ++i) {
            auto& slot = slots_[i];
            if (slot.player) continue;
            slot = Slot{};
            slot.player = &player;
            slot.sink = &sink;
            slot.generation = ++generation_;
            (void)slot.clock.start(last_now_, position_ns);
            slot.interest.state = State::active;
            slot.interest.immediate = true;
            return Token{i, slot.generation};
        }
        return std::nullopt;
    }

    // Validate the actual attachment before a serialized owner retires
    // transport staging. A stale token or a different sink is not authority.
    [[nodiscard]] bool attached_to(Token token,const AudioPacketSink& sink) const noexcept
    {
        const auto* slot=find(token);
        return slot&&slot->sink==&sink;
    }

    // Detach pauses the borrowed player and discards any held packet. The
    // owner must stop it before reusing a source whose timeline is changing.
    [[nodiscard]] bool detach(Token token) noexcept
    {
        auto* slot = find(token);
        if (!slot) return false;
        slot->player->pause();
        *slot = Slot{};
        return true;
    }

    // Serialized track replacement. The caller must first drain or discard
    // old transport staging and provide a distinct sink bound to the new
    // track; this reactor only owns the held (not yet staged) packet.
    // Invalid requests preserve the old attachment. Once replacement starts,
    // old callbacks are stale even if stopping or spawning fails.
    struct Replacement {
        std::optional<Token> token;
        NativePlaybackSession::Start start;
    };
    [[nodiscard]] Replacement replace_source(Token token, AudioPacketSink& next_sink,
        const char* executable, const char* const* args, std::uint32_t count,
        std::uint32_t grace_ms, std::uint32_t kill_ms, std::uint64_t position_ns=0) noexcept
        requires requires(Player& player) {
            { player.replace(executable,args,count,grace_ms,kill_ms) };
        }
    {
        auto* slot=find(token);
        if(!slot || grace_ms>10000 || kill_ms>10000 || !executable)
            return {{},{MSSV_SESSION_SPAWN_FAILED,EINVAL,0}};
        if(generation_==std::numeric_limits<std::uint64_t>::max())
            return {{},{MSSV_SESSION_SPAWN_FAILED,EOVERFLOW,0}};
        for(const auto& item:slots_)
            if(item.sink==&next_sink) return {{},{MSSV_SESSION_SPAWN_FAILED,EBUSY,0}};
        auto* player=slot->player;
        (void)detach(token);
        const auto started=player->replace(executable,args,count,grace_ms,kill_ms);
        if(started.status!=MSSV_SESSION_STARTED)return {{},started};
        // No callback/reentry is allowed during replace. Capacity and
        // generation were reserved by detaching the same serialized slot.
        return {attach(*player,next_sink,position_ns),started};
    }

    [[nodiscard]] bool pause(Token token) noexcept
    {
        auto* slot = find(token);
        if (!slot || terminal(slot->interest.state)) return false;
        slot->player->pause();
        slot->interest = Interest{};
        slot->interest.state = State::paused;
        (void)slot->clock.pause(last_now_);
        return true;
    }

    [[nodiscard]] bool resume(Token token) noexcept
    {
        auto* slot = find(token);
        if (!slot || slot->interest.state != State::paused) return false;
        slot->player->resume();
        (void)slot->clock.resume(last_now_);
        slot->interest = Interest{};
        slot->interest.state = State::active;
        slot->interest.immediate = true;
        return true;
    }

    [[nodiscard]] std::optional<Token> token_at(std::size_t index) const noexcept
    {
        if (index >= Capacity || !slots_[index].player) return std::nullopt;
        return Token{index, slots_[index].generation};
    }

    [[nodiscard]] bool notify_io_error(Token token, int fd, int error) noexcept
    {
        auto* slot = find(token);
        if (!slot || fd < 0 || (slot->interest.read_fd != fd && slot->interest.write_fd != fd))
            return false;
        fail(*slot, error);
        return true;
    }

    [[nodiscard]] std::optional<Interest> interest(Token token) const noexcept
    {
        const auto* slot = find(token);
        if (!slot) return std::nullopt;
        return slot->interest;
    }

    [[nodiscard]] std::optional<Outcome> outcome(Token token) const noexcept
    {
        const auto* slot = find(token);
        if (!slot) return std::nullopt;
        return Outcome{slot->interest.state, slot->error, slot->last};
    }

    // Read-only observation at the most recent run_ready time. It does not
    // advance the reactor clock or make new readiness decisions. A sink
    // may accept by staging, so buffered_ns is a logical estimate, not
    // a measurement of remote playback or UDP delivery.
    [[nodiscard]] std::optional<AudioPlayoutClock::Snapshot> playout(Token token) const noexcept
    {
        const auto* slot = find(token);
        if (!slot) return std::nullopt;
        auto clock = slot->clock;
        return clock.snapshot(last_now_);
    }

    [[nodiscard]] bool notify_readable(Token token, int fd) noexcept
    {
        auto* slot = find(token);
        if (!slot || fd < 0 || slot->interest.state != State::active ||
            slot->interest.read_fd != fd) return false;
        slot->interest.immediate = true;
        return true;
    }

    // With no writable fd, external readiness may be signaled using -1.
    [[nodiscard]] bool notify_writable(Token token, int fd) noexcept
    {
        auto* slot = find(token);
        if (!slot || slot->interest.state != State::blocked ||
            slot->interest.write_fd != fd) return false;
        slot->interest.immediate = true;
        return true;
    }

    // Owner events for connection-backed sinks must also match the sink
    // attached to the reactor token. An fd-backed wait uses the fd overload.
    [[nodiscard]] bool notify_writable(Token token,const AudioPacketSink& sink) noexcept
    {
        const auto* slot=find(token);
        return slot&&slot->sink==&sink&&notify_writable(token,-1);
    }

    // At most one player tick or held-packet retry per attachment per pass.
    // Rotating the starting slot prevents a permanently favored first bot.
    // A held packet freezes that player's ticks until accepted or failed.
    [[nodiscard]] bool run_ready(std::uint64_t now_ns) noexcept
    {
        return run_ready_if(now_ns,[](Token) noexcept {return true;});
    }

    // The owner may defer one attachment without pausing its timeline,
    // retrying its held packet or blocking other eligible players. Predicate
    // must not mutate/reenter the reactor. A deferred deadline is checked
    // again when eligible; it is not extended. Token includes generation.
    template<class Eligible>
    [[nodiscard]] bool run_ready_if(std::uint64_t now_ns,Eligible&& eligible) noexcept
    {
        if ((seen_time_ && now_ns < last_now_) ||
            now_ns > std::numeric_limits<std::uint64_t>::max() - transport_timeout_ns)
            return false;
        seen_time_ = true;
        last_now_ = now_ns;
        for (std::size_t n = 0; n < Capacity; ++n) {
            const auto index=(cursor_ + n) % Capacity;
            auto& slot = slots_[index];
            if (!slot.player || terminal(slot.interest.state) ||
                slot.interest.state == State::paused ||
                !eligible(Token{index,slot.generation})) continue;
            const bool due = slot.interest.deadline_ns && now_ns >= *slot.interest.deadline_ns;
            if (slot.interest.state == State::blocked && due) {
                fail(slot, ETIMEDOUT);
                continue;
            }
            if (!slot.interest.immediate && !due) continue;
            if (slot.held.size != 0) {
                deliver(slot, now_ns, true);
                continue;
            }
            slot.last = slot.player->tick(now_ns, slot.held);
            slot.interest = Interest{};
            slot.interest.state = State::active;
            using Action = typename Player::Action;
            switch (slot.last.action) {
            case Action::idle:
                slot.interest.state = State::idle;
                (void)slot.clock.pause(now_ns);
                break;
            case Action::paused:
                slot.interest.state = State::paused;
                (void)slot.clock.pause(now_ns);
                break;
            case Action::completed:
                slot.interest.state = State::completed;
                (void)slot.clock.pause(now_ns);
                break;
            case Action::failed: fail(slot, slot.last.error); break;
            case Action::invalid_time: fail(slot, EINVAL); break;
            case Action::wait:
                refresh(slot);
                break;
            case Action::packet:
                if (slot.held.size == 0 || slot.held.size > slot.held.bytes.size()) {
                    fail(slot, EIO);
                    break;
                }
                deliver(slot, now_ns, false);
                break;
            }
        }
        cursor_ = (cursor_ + 1) % Capacity;
        return true;
    }

private:
    struct Slot {
        Player* player = nullptr;
        AudioPacketSink* sink = nullptr;
        std::uint64_t generation = 0;
        typename Player::Packet held{};
        typename Player::Step last{};
        Interest interest{};
        AudioPlayoutClock clock{};
        int error = 0;
    };

    static bool terminal(State state) noexcept
    {
        return state == State::completed || state == State::failed || state == State::idle;
    }
    const Slot* find(Token token) const noexcept
    {
        if (token.slot >= Capacity || token.generation == 0) return nullptr;
        const auto& slot = slots_[token.slot];
        return slot.player && slot.generation == token.generation ? &slot : nullptr;
    }
    Slot* find(Token token) noexcept
    {
        if (token.slot >= Capacity || token.generation == 0) return nullptr;
        auto& slot = slots_[token.slot];
        return slot.player && slot.generation == token.generation ? &slot : nullptr;
    }
    static void refresh(Slot& slot) noexcept
    {
        slot.interest = Interest{};
        slot.interest.state = State::active;
        slot.interest.immediate = slot.last.immediate;
        slot.interest.read_fd = slot.last.read_fd;
        slot.interest.deadline_ns = slot.last.deadline_ns;
    }
    void fail(Slot& slot, int error) noexcept
    {
        slot.player->pause();
        (void)slot.clock.pause(last_now_);
        slot.held.size = 0;
        slot.interest = Interest{};
        slot.interest.state = State::failed;
        slot.error = error != 0 ? error : EIO;
    }
    void deliver(Slot& slot, std::uint64_t now_ns, bool retry) noexcept
    {
        // Preflight on a copy: an unrepresentable position must fail before
        // the irreversible sink call. Commit only on full acceptance.
        auto next_clock = slot.clock;
        if (!next_clock.accepted(now_ns)) {
            fail(slot, EOVERFLOW);
            return;
        }
        const auto old_timeout = slot.interest.state == State::blocked
            ? slot.interest.deadline_ns : std::nullopt;
        switch (slot.sink->send({slot.held.bytes.data(), slot.held.size})) {
        case AudioPacketSink::Result::accepted:
            slot.clock = next_clock;
            slot.held.size = 0;
            refresh(slot);
            // A delayed transport acceptance moves the next eligible send
            // at least one packet period forward. Do not issue a catch-up
            // burst after backpressure or reuse stale source readiness.
            if (retry) {
                slot.interest.read_fd = -1;
                slot.interest.deadline_ns = now_ns + AudioPacketScheduler::period_ns;
                slot.interest.immediate = false;
            }
            break;
        case AudioPacketSink::Result::would_block:
            slot.interest = Interest{};
            slot.interest.state = State::blocked;
            slot.interest.write_fd = slot.sink->writable_fd();
            slot.interest.deadline_ns = old_timeout.value_or(now_ns + transport_timeout_ns);
            break;
        case AudioPacketSink::Result::failed:
            fail(slot, EIO);
            break;
        }
    }

    std::array<Slot, Capacity> slots_{};
    std::uint64_t generation_ = 0;
    std::uint64_t last_now_ = 0;
    std::size_t cursor_ = 0;
    bool seen_time_ = false;
};
} // namespace mssv
#endif
