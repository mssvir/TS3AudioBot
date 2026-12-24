#include "mssv/native_playback_session.h"
#include <chrono>
#include <cstdint>
#include <iostream>
#include <poll.h>
#include <stdexcept>
#include <thread>

namespace {
using Player = mssv::NativePlaybackSession;
using Clock = std::chrono::steady_clock;

void expect(bool condition, const char* message)
{
    if (!condition) throw std::runtime_error(message);
}

void exercise(Player& player, const char* command, bool success, std::size_t expected_packets,
              std::size_t expected_tail, const Clock::time_point epoch)
{
    const char* args[] = {"-c", command};
    expect(player.start("/bin/sh", args, 2).status == MSSV_SESSION_STARTED, "fixture start");
    expect(player.start("/bin/sh", args, 2).error == EBUSY, "duplicate start rejected");
    Player::Packet out;
    player.pause();
    const auto now_ns = [&] {
        return static_cast<std::uint64_t>(
            std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now() - epoch).count());
    };
    expect(player.tick(now_ns(), out).action == Player::Action::paused, "paused");
    player.resume();
    std::size_t packets = 0;
    const auto limit = Clock::now() + std::chrono::seconds{5};
    while (Clock::now() < limit) {
        const auto now = now_ns();
        const auto step = player.tick(now, out);
        expect(step.action != Player::Action::invalid_time, "monotonic domain");
        if (step.action == Player::Action::packet) {
            expect(out.size > 0 && out.size <= out.bytes.size(), "packet bounds");
            ++packets;
        } else if (step.action == Player::Action::completed || step.action == Player::Action::failed) {
            expect((step.action == Player::Action::completed) == success, "EOF and decoder result");
            expect(step.exit_kind == MSSV_SESSION_EXIT_CODE &&
                step.exit_value == (success ? 0 : 7), "actual exit status propagated");
            expect(step.discarded_tail == expected_tail && packets == expected_packets, "complete data");
            expect(player.tick(now_ns(), out).action == step.action && out.size == 0, "terminal stable");
            expect(player.stop(100, 1000) == 0 && mssv_session_active_count() == 0, "cleanup");
            expect(player.tick(now_ns(), out).action == Player::Action::idle, "idle after stop");
            return;
        }
        if (step.immediate) continue;
        auto wait_ms = 25;
        if (step.deadline_ns && *step.deadline_ns > now)
            wait_ms = static_cast<int>(std::min<std::uint64_t>(25,
                (*step.deadline_ns - now + 999999) / 1000000));
        if (step.read_fd >= 0) {
            pollfd fd{step.read_fd, POLLIN, 0};
            const auto ready = poll(&fd, 1, wait_ms);
            expect(ready >= 0 || errno == EINTR, "readable wait");
        } else {
            std::this_thread::sleep_for(std::chrono::milliseconds(wait_ms));
        }
    }
    throw std::runtime_error("fixture deadline");
}

void exit_timeout()
{
    Player player(1, 32000);
    const char* args[] = {"-c", "exec 1>&-; exec /bin/sleep 30"};
    expect(player.start("/bin/sh", args, 2).status == MSSV_SESSION_STARTED, "closed stdout fixture");
    Player::Packet out;
    const auto epoch = Clock::now();
    const auto limit = epoch + std::chrono::seconds{3};
    while (Clock::now() < limit) {
        const auto now = static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now() - epoch).count());
        const auto step = player.tick(now, out);
        expect(step.action == Player::Action::wait && out.size == 0, "no output from fixture");
        if (step.deadline_ns) {
            const auto expired = player.tick(now + Player::exit_wait_timeout_ns, out);
            expect(expired.action == Player::Action::failed && expired.error == ETIMEDOUT,
                "EOF without decoder exit times out");
            expect(player.stop(100, 1000) == 0 && mssv_session_active_count() == 0,
                "timeout explicit cleanup");
            return;
        }
        if (step.read_fd >= 0) {
            pollfd fd{step.read_fd, POLLIN, 0};
            expect(poll(&fd, 1, 25) >= 0 || errno == EINTR, "EOF wait");
        } else std::this_thread::sleep_for(std::chrono::milliseconds{1});
    }
    throw std::runtime_error("closed stdout was not observed");
}
}
int main()
{
    try {
        exit_timeout();
        const auto epoch = Clock::now();
        Player player(1, 32000);
        exercise(player, "head -c 3841 /dev/zero", true, 2, 1, epoch);
        exercise(player, "exit 7", false, 0, 0, epoch);
        Player stereo(2, 32000);
        exercise(stereo, "head -c 7683 /dev/zero", true, 2, 3, epoch);
        const char* args[] = {"30"};
        expect(player.start("/bin/sleep", args, 1).status == MSSV_SESSION_STARTED, "long decoder");
        const char* next[]={"-c","head -c 1920 /dev/zero"};
        expect(player.replace("/bin/sh",next,2,10001,1000).error==EINVAL&&
            player.start("/bin/sh",next,2).error==EBUSY,"invalid replacement leaves current source");
        expect(player.replace("/nonexistent/mssv-test-decoder",nullptr,0,100,1000).status!=MSSV_SESSION_STARTED&&
            mssv_session_active_count()==0,"failed replacement leaves no old process");
        expect(player.start("/bin/sleep",args,1).status==MSSV_SESSION_STARTED,"new source after failure");
        expect(player.replace("/bin/sh",next,2,100,1000).status==MSSV_SESSION_STARTED,
            "replace only after old process stopped");
        expect(player.stop(100,1000)==0&&mssv_session_active_count()==0,"replacement cleanup");
        exercise(player,"head -c 1920 /dev/zero",true,1,0,epoch);
        std::cout << "mssv native playback session tests: ok\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
