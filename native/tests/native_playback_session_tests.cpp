#include "mssv/native_playback_session.h"
#include <chrono>
#include <cstdint>
#include <iostream>
#include <poll.h>
#include <stdexcept>
#include <thread>
#include <sys/syscall.h>
#include <linux/memfd.h>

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

// Self-executable fixture validates the forced pipe-only argv and waits
// for explicit input EOF. It emits exactly one stereo PCM frame.
int hls_child(int argc,char** argv)
{
    bool pipe=false,demux=false;
    for(int i=1;i+1<argc;++i){
        const std::string_view a(argv[i]),b(argv[i+1]);
        if(a=="-protocol_whitelist"&&b=="pipe")pipe=true;
        if(a=="-f"&&(b=="mpegts"||b=="mov"))demux=true;
    }
    if(!pipe||!demux)return 10;
    std::array<char,4096> input{};
    std::size_t total=0;
    for(;;){
        const auto n=read(STDIN_FILENO,input.data(),input.size());
        if(n<0&&errno==EINTR)continue;
        if(n<0)return 11;
        if(!n)break;
        total+=static_cast<std::size_t>(n);
    }
    if(total!=188)return 12;
    std::array<char,3840> pcm{};
    std::size_t offset=0;
    while(offset<pcm.size()){
        const auto n=write(STDOUT_FILENO,pcm.data()+offset,pcm.size()-offset);
        if(n<0&&errno==EINTR)continue;
        if(n<=0)return 13;
        offset+=static_cast<std::size_t>(n);
    }
    return 0;
}
void hls_input_lifecycle()
{
    using D=mssv::HlsDecoderInput;
    using F=mssv::audio::FfmpegFileFormat;
    Player player(2,64000,Player::Stderr::discard);
    expect(player.start_hls("/proc/self/exe",0,F::mpegts,0).status!=MSSV_SESSION_STARTED,"zero generation");
    expect(player.start_hls("/proc/self/exe",9,F::mp3,0).status!=MSSV_SESSION_STARTED,"unsupported HLS demuxer");
    expect(player.start_hls("/proc/self/exe",9,F::mpegts,3).status==MSSV_SESSION_STARTED,"HLS decoder start");
    expect(player.start_hls("/proc/self/exe",10,F::mpegts,4).error==EBUSY,"duplicate HLS start");
    D::Descriptor scratch(static_cast<int>(syscall(SYS_memfd_create,"mssv-fixture",MFD_CLOEXEC|MFD_ALLOW_SEALING)));
    std::array<char,188> bytes{};bytes[0]=0x47;
    expect(scratch&&write(scratch.get(),bytes.data(),bytes.size())==188,"fixture bytes");
    expect(fcntl(scratch.get(),F_ADD_SEALS,F_SEAL_WRITE|F_SEAL_GROW|F_SEAL_SHRINK|F_SEAL_SEAL)==0,"fixture seals");
    const auto path="/proc/self/fd/"+std::to_string(scratch.get());
    D::Descriptor media(open(path.c_str(),O_RDONLY|O_CLOEXEC)),init;
    scratch.reset();
    expect(player.stage_hls(8,20,3,init,media)==D::Stage::stale&&bool(media),"stale input");
    expect(player.stage_hls(9,20,4,init,media)==D::Stage::reset_required&&bool(media),"reset boundary");
    expect(player.stage_hls(9,20,3,init,media)==D::Stage::accepted&&!media,"current input");
    player.pause();
    expect(player.hls_writable_fd()<0&&player.pump_hls(9).state==D::State::blocked,"paused input");
    player.resume();
    expect(player.hls_writable_fd()>=0&&player.pump_hls(9).state==D::State::segment_done,"whole segment accepted");
    expect(player.finish_hls(8).state==D::State::stale&&player.finish_hls(9).state==D::State::ended,"explicit EOF");
    const auto start=Clock::now(),limit=start+std::chrono::seconds(5);
    Player::Packet out;unsigned packets=0;bool completed=false;
    while(Clock::now()<limit){
        auto now=static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now()-start).count());
        auto r=player.tick(now,out);
        if(r.action==Player::Action::packet)++packets;
        else if(r.action==Player::Action::completed){completed=true;break;}
        else expect(r.action!=Player::Action::failed,"HLS decoder drain");
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    expect(completed&&packets==1,"HLS final PCM and exit");
    expect(player.stop(100,1000)==0&&mssv_session_active_count()==0&&!player.hls_input_active(),"HLS cleanup");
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
int main(int argc,char** argv)
{
    if(argc>1&&std::string_view(argv[1])=="-hide_banner")return hls_child(argc,argv);
    try {
        hls_input_lifecycle();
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
