// Licensed under the Open Software License v. 3.0.
#include "mssv/native_playback_session.h"
#include <opus.h>
#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <iostream>
#include <memory>
#include <poll.h>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

namespace {
using Player = mssv::NativePlaybackSession;
using Clock = std::chrono::steady_clock;
using Packets = std::vector<std::vector<std::uint8_t>>;

void expect(bool ok, const char* message) {
    if (!ok) throw std::runtime_error(message);
}

std::vector<const char*> args(const char* url, const char* seek) {
    return {"-hide_banner", "-nostdin", "-loglevel", "error", "-filter_threads", "1",
        "-threads", "1", "-protocol_whitelist", "http,tcp", "-http_persistent", "0",
        "-multiple_requests", "0", "-i", url, "-ss", seek, "-ac", "2", "-ar", "48000",
        "-threads", "1", "-f", "s16le", "-acodec", "pcm_s16le", "pipe:1"};
}

std::uint64_t time_ns(Clock::time_point epoch) {
    return static_cast<std::uint64_t>(
        std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now()-epoch).count());
}

Packets collect(Player& player, Clock::time_point epoch, std::size_t pcm_bytes,
                bool first_only = false) {
    Packets packets;
    Player::Packet out;
    const auto deadline = Clock::now() + std::chrono::seconds{12};
    while (Clock::now() < deadline) {
        const auto now = time_ns(epoch);
        const auto step = player.tick(now, out);
        if (step.action == Player::Action::packet) {
            expect(out.size > 0 && out.size <= out.bytes.size(), "packet bounds");
            packets.emplace_back(out.bytes.begin(), out.bytes.begin()+out.size);
            expect(packets.size() <= pcm_bytes/3840, "packet count exceeds reference");
            if (first_only) return packets;
        } else if (step.action == Player::Action::completed) {
            expect(step.exit_kind == MSSV_SESSION_EXIT_CODE && step.exit_value == 0,
                "actual FFmpeg exit code");
            expect(packets.size() == pcm_bytes/3840 && step.discarded_tail == pcm_bytes%3840,
                "decoded HLS frame and tail count must match independent PCM reference");
            expect(player.tick(time_ns(epoch), out).action == Player::Action::completed &&
                out.size == 0, "terminal stable without duplicate packet");
            return packets;
        } else {
            expect(step.action == Player::Action::wait, "unexpected playback step");
        }
        if (step.immediate) continue;
        int ms = 25;
        if (step.deadline_ns && *step.deadline_ns > now)
            ms = static_cast<int>(std::min<std::uint64_t>(25,
                (*step.deadline_ns-now+999999)/1000000));
        if (step.read_fd >= 0) {
            pollfd fd{step.read_fd, POLLIN, 0};
            expect(poll(&fd, 1, ms) >= 0 || errno == EINTR, "readable wait");
        } else std::this_thread::sleep_for(std::chrono::milliseconds(ms));
    }
    throw std::runtime_error("bounded HLS fixture deadline");
}

void validate_opus(const Packets& packets) {
    int error = OPUS_OK;
    std::unique_ptr<OpusDecoder, decltype(&opus_decoder_destroy)> decoder(
        opus_decoder_create(48000, 2, &error), opus_decoder_destroy);
    expect(decoder && error == OPUS_OK, "decoder");
    std::array<opus_int16, 1920> pcm{};
    bool audible = false;
    for (const auto& packet : packets) {
        expect(opus_decode(decoder.get(), packet.data(), static_cast<opus_int32>(packet.size()),
            pcm.data(), 960, 0) == 960, "actual decodable stereo 20 ms packet");
        audible |= std::any_of(pcm.begin(), pcm.end(), [](auto s){return s != 0;});
    }
    expect(audible, "synthetic audio must not be entirely silent");
}

void stop(Player& player) {
    expect(player.stop(100, 1000)==0 && mssv_session_active_count()==0, "session cleanup");
}
}

int main(int argc, char** argv) {
    if (argc != 5) return 2;
    try {
        const std::string url(argv[2]);
        expect(url.rfind("http://127.0.0.1:",0)==0, "loopback HLS only");
        const auto whole = std::stoull(argv[3]), seek = std::stoull(argv[4]);
        expect(whole > seek && seek >= 3840 && whole <= 1024*1024, "bounded PCM references");
        auto full_args = args(argv[2], "0");
        auto seek_args = args(argv[2], "1");
        const auto epoch = Clock::now();
        Player player(2, 64000);
        const auto begin = [&](const auto& a) {
            expect(player.start(argv[1], a.data(), static_cast<std::uint32_t>(a.size())).status
                == MSSV_SESSION_STARTED, "FFmpeg start");
        };
        begin(full_args);
        player.pause();
        Player::Packet out;
        expect(player.tick(time_ns(epoch), out).action == Player::Action::paused, "paused");
        player.resume();
        const auto full = collect(player, epoch, whole);
        validate_opus(full);
        stop(player);
        std::cout << "MSSV_HLS_FULL_DRAIN_PASS packets=" << full.size() << '\n';
        begin(seek_args);
        const auto reference = collect(player, epoch, seek);
        validate_opus(reference);
        stop(player);
        begin(full_args);
        expect(collect(player, epoch, whole, true).size()==1, "old generation started");
        expect(player.replace(argv[1], seek_args.data(), static_cast<std::uint32_t>(seek_args.size()),
            100, 1000).status == MSSV_SESSION_STARTED, "replace only after cleanup");
        const auto replacement = collect(player, epoch, seek);
        expect(replacement == reference, "seek replacement must match clean seek, no old PCM/encoder state");
        validate_opus(replacement);
        stop(player);
        std::cout << "MSSV_HLS_SEEK_REPLACEMENT_PASS packets=" << replacement.size() << '\n';
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "HLS lifecycle fixture failed: " << e.what() << '\n';
        return 1;
    }
}
