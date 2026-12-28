#include "mssv/playback_poll_driver.h"
#include <chrono>
#include <array>
#include <cstdio>
#include <memory>
#include <sys/resource.h>
#include <dirent.h>
#include <iostream>
#include <stdexcept>
#include <string_view>
#include <unistd.h>

namespace {
using Player = mssv::NativePlaybackSession;
using Reactor = mssv::PlaybackReactor<Player, 2>;
using Driver = mssv::PlaybackPollDriver<Reactor>;
using Clock = std::chrono::steady_clock;

void expect(bool condition, const char* message)
{
    if (!condition) throw std::runtime_error(message);
}
class Sink final : public mssv::AudioPacketSink {
public:
    bool blocked = false;
    unsigned count = 0, rejected = 0;
    Result send(std::span<const std::uint8_t> packet) noexcept override
    {
        if (packet.empty() || packet.size() > 1275) return Result::failed;
        if (blocked) { ++rejected; return Result::would_block; }
        ++count;
        return Result::accepted;
    }
};
void run_pair()
{
    Player a(1, 32000), b(1, 32000);
    Sink sa, sb;
    Reactor reactor;
    Driver driver;
    sa.blocked = true;
    const char* args[] = {"-c", "head -c 3840 /dev/zero"};
    expect(a.start("/bin/sh", args, 2).status == MSSV_SESSION_STARTED, "first decoder");
    expect(b.start("/bin/sh", args, 2).status == MSSV_SESSION_STARTED, "second decoder");
    const auto at = reactor.attach(a, sa), bt = reactor.attach(b, sb);
    expect(at && bt, "attached");
    const auto epoch = Clock::now();
    const auto now_ns = [&] {
        return static_cast<std::uint64_t>(
            std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now() - epoch).count());
    };
    bool released = false;
    const auto end = epoch + std::chrono::seconds{5};
    while (Clock::now() < end) {
        expect(reactor.run_ready(now_ns()), "shared dispatch");
        const auto as = reactor.outcome(*at), bs = reactor.outcome(*bt);
        expect(as && bs && as->state != Reactor::State::failed && bs->state != Reactor::State::failed,
            "both sessions healthy");
        if (!released && as->state == Reactor::State::blocked && bs->state == Reactor::State::completed) {
            expect(sa.count == 0 && sa.rejected == 1 && sb.count == 2, "blocked sink did not stall other player");
            sa.blocked = false;
            expect(reactor.notify_writable(*at, -1), "external readiness");
            released = true;
        }
        if (as->state == Reactor::State::completed && bs->state == Reactor::State::completed) {
            expect(released && sa.count == 2 && sb.count == 2, "all packets accepted");
            expect(reactor.playout(*at)->accepted_packets==sa.count&&
                reactor.playout(*bt)->accepted_packets==sb.count,"actual process packet accounting");
            expect(reactor.detach(*at) && reactor.detach(*bt), "detached");
            expect(a.stop(100, 1000) == 0 && b.stop(100, 1000) == 0 &&
                mssv_session_active_count() == 0, "all decoders cleaned");
            expect(driver.wait(reactor, now_ns()).state == Driver::State::idle, "idle does not block");
            return;
        }
        const auto result = driver.wait(reactor, now_ns());
        expect(result.state == Driver::State::ready || result.state == Driver::State::interrupted,
            "valid poll wait");
    }
    throw std::runtime_error("shared playback test deadline");
}
void replace_blocked_source()
{
    Player player(1,32000);
    Sink old_sink,new_sink,other_sink;
    Reactor reactor;
    Driver driver;
    old_sink.blocked=true;
    const char* original[]={"-c","head -c 3840 /dev/zero; exec /bin/sleep 30"};
    const char* next[]={"-c","head -c 1920 /dev/zero"};
    expect(player.start("/bin/sh",original,2).status==MSSV_SESSION_STARTED,"old decoder");
    const auto old=reactor.attach(player,old_sink);
    expect(old.has_value(),"old attachment");
    const auto epoch=Clock::now();
    const auto now=[&]{return static_cast<std::uint64_t>(
        std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now()-epoch).count());};
    while(Clock::now()<epoch+std::chrono::seconds(2)){
        expect(reactor.run_ready(now()),"old tick");
        if(reactor.outcome(*old)->state==Reactor::State::blocked)break;
        expect(driver.wait(reactor,now()).state==Driver::State::ready,"old wait");
    }
    expect(reactor.outcome(*old)->state==Reactor::State::blocked&&old_sink.count==0,"old packet held");
    expect(!reactor.replace_source(*old,old_sink,"/bin/sh",next,2,100,1000).token&&
        reactor.interest(*old).has_value(),"same sink rejected");
    expect(!reactor.replace_source(*old,new_sink,"/bin/sh",next,2,10001,1000).token&&
        reactor.interest(*old).has_value(),"invalid cleanup budget preserves attachment");
    const auto replacement=reactor.replace_source(*old,new_sink,"/bin/sh",next,2,100,1000,123);
    expect(replacement.token&&replacement.start.status==MSSV_SESSION_STARTED&&
        !reactor.interest(*old)&&!reactor.notify_writable(*old,-1),"new generation invalidates old callbacks");
    const auto token=*replacement.token;
    expect(reactor.playout(token)->position_ns==123&&reactor.playout(token)->accepted_packets==0,"new offset");
    while(Clock::now()<epoch+std::chrono::seconds(5)){
        expect(reactor.run_ready(now()),"new tick");
        const auto outcome=reactor.outcome(token);
        expect(outcome&&outcome->state!=Reactor::State::failed,"new source healthy");
        if(outcome->state==Reactor::State::completed){
            expect(new_sink.count==1&&old_sink.count==0&&reactor.playout(token)->accepted_packets==1,
                "no held old packet escapes replacement");
            const auto failed=reactor.replace_source(token,other_sink,"/nonexistent/mssv-test-decoder",
                nullptr,0,100,1000);
            expect(!failed.token&&failed.start.status!=MSSV_SESSION_STARTED&&!reactor.interest(token)&&
                mssv_session_active_count()==0,"failed replacement detaches and cleans old decoder");
            return;
        }
        expect(driver.wait(reactor,now()).state==Driver::State::ready,"new wait");
    }
    throw std::runtime_error("replacement deadline");
}
std::size_t open_fds()
{
    DIR* dir=opendir("/proc/self/fd");
    expect(dir!=nullptr,"open fd census");
    std::size_t n=0;
    while(const auto* entry=readdir(dir))
        if(entry->d_name[0]!='.')++n;
    expect(closedir(dir)==0,"close fd census");
    return n; // includes the census descriptor itself in both samples
}

std::int64_t cpu_us(const rusage& r)
{
    return (static_cast<std::int64_t>(r.ru_utime.tv_sec)+r.ru_stime.tv_sec)*1'000'000+
        r.ru_utime.tv_usec+r.ru_stime.tv_usec;
}

// Synthetic media-only scaling measurement: one owner, one shared reactor,
// real FFmpeg children, no sockets. RSS fields are Linux high-water marks
// for this test process and the largest reaped child, not aggregate RSS.
template<std::size_t N>
void run_fanout(const char* ffmpeg)
{
    using R=mssv::PlaybackReactor<Player,N>;
    using D=mssv::PlaybackPollDriver<R>;
    constexpr unsigned packets=100;
    const auto fd_baseline=open_fds();
    expect(mssv_session_active_count()==0,"clean fanout start");
    rusage before{},children_before{},after{},children_after{};
    expect(getrusage(RUSAGE_SELF,&before)==0&&getrusage(RUSAGE_CHILDREN,&children_before)==0,
        "read initial resource counters");
    const auto start=Clock::now();
    {
        std::array<std::unique_ptr<Player>,N> players;
        std::array<Sink,N> sinks{};
        std::array<typename R::Token,N> tokens{};
        R reactor;
        D driver;
        // Limit decoder/filter thread fanout; do not install dependencies
        // or touch the runner's existing CPU/memory/task limits.
        const char* args[]={"-hide_banner","-nostdin","-loglevel","error",
            "-cpucount","1","-filter_threads","1","-filter_complex_threads","1","-threads","1",
            "-f","lavfi","-i","sine=frequency=440:sample_rate=48000:duration=2",
            "-map","0:a:0","-ac","1","-ar","48000","-threads","1",
            "-acodec","pcm_s16le","-f","s16le","pipe:1"};
        for(std::size_t i=0;i<N;++i){
            players[i]=std::make_unique<Player>(1,32000);
            expect(players[i]->start(ffmpeg,args,static_cast<std::uint32_t>(std::size(args))).status==
                MSSV_SESSION_STARTED,"fanout FFmpeg start");
            const auto token=reactor.attach(*players[i],sinks[i]);
            expect(token.has_value(),"fanout attach");
            tokens[i]=*token;
        }
        expect(mssv_session_active_count()==N,"all decoder sessions admitted");
        const auto now_ns=[&]{
            return static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(
                Clock::now()-start).count());
        };
        bool all_done=false;
        while(Clock::now()-start<std::chrono::seconds{15}){
            expect(reactor.run_ready(now_ns()),"fanout dispatch");
            all_done=true;
            for(std::size_t i=0;i<N;++i){
                const auto out=reactor.outcome(tokens[i]);
                expect(out&&out->state!=R::State::failed&&out->state!=R::State::idle,
                    "fanout player healthy");
                all_done=all_done&&out->state==R::State::completed;
            }
            if(all_done)break;
            const auto wait=driver.wait(reactor,now_ns());
            expect(wait.state==D::State::ready||wait.state==D::State::interrupted,"fanout poll");
        }
        expect(all_done,"fanout deadline");
        for(std::size_t i=0;i<N;++i){
            expect(sinks[i].count==packets&&sinks[i].rejected==0,"exact per-stream packet count");
            expect(reactor.detach(tokens[i])&&players[i]->stop(100,1000)==0,"fanout detach and reap");
        }
        expect(mssv_session_active_count()==0,"fanout session quota released");
    }
    const auto elapsed_us=std::chrono::duration_cast<std::chrono::microseconds>(Clock::now()-start).count();
    expect(open_fds()==fd_baseline,"fanout fd baseline restored");
    expect(getrusage(RUSAGE_SELF,&after)==0&&getrusage(RUSAGE_CHILDREN,&children_after)==0,
        "read final resource counters");
    const auto self=cpu_us(after)-cpu_us(before),children=cpu_us(children_after)-cpu_us(children_before);
    expect(self>=0&&children>=0&&elapsed_us>0,"valid resource deltas");
    std::printf("MSSV_NATIVE_FANOUT bots=%zu packets=%zu elapsed_us=%lld owner_cpu_us=%lld "
        "reaped_children_cpu_us=%lld owner_peak_rss_kib=%ld largest_child_peak_rss_kib=%ld fd_cleanup=PASS\n",
        N,N*packets,static_cast<long long>(elapsed_us),static_cast<long long>(self),
        static_cast<long long>(children),after.ru_maxrss,children_after.ru_maxrss);
}

// A transport replacement must not retry the old reactor's held packet.
// The new attachment can only send data from its newly started decoder.
void replacement_discards_pending()
{
    const auto fd_baseline=open_fds();
    {
        Player player(1,32000);
        Sink old_sink,new_sink;
        Reactor reactor;
        Driver driver;
        old_sink.blocked=true;
        const char* old_args[]={"-c","head -c 3840 /dev/zero"};
        const char* new_args[]={"-c","head -c 1920 /dev/zero"};
        expect(player.start("/bin/sh",old_args,2).status==MSSV_SESSION_STARTED,"replacement old decoder");
        const auto old=reactor.attach(player,old_sink);
        expect(old.has_value(),"replacement old attachment");
        const auto start=Clock::now();
        const auto ns=[&]{
            return static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(
                Clock::now()-start).count());
        };
        while(Clock::now()-start<std::chrono::seconds{5}){
            expect(reactor.run_ready(ns()),"replacement old dispatch");
            const auto out=reactor.outcome(*old);
            expect(out&&out->state!=Reactor::State::failed,"replacement old healthy");
            if(out->state==Reactor::State::blocked)break;
            const auto wait=driver.wait(reactor,ns());
            expect(wait.state==Driver::State::ready||wait.state==Driver::State::interrupted,"replacement old poll");
        }
        expect(old_sink.rejected==1&&old_sink.count==0,"old packet held");
        expect(reactor.detach(*old)&&player.stop(100,1000)==0,"discard old attachment and decoder");
        expect(player.start("/bin/sh",new_args,2).status==MSSV_SESSION_STARTED,"replacement new decoder");
        const auto fresh=reactor.attach(player,new_sink);
        expect(fresh&&fresh->slot==old->slot&&fresh->generation!=old->generation,
            "replacement generation changes");
        expect(!reactor.notify_writable(*old,-1)&&!reactor.detach(*old)&&!reactor.outcome(*old),
            "old readiness and lifecycle callbacks cannot touch replacement");
        while(Clock::now()-start<std::chrono::seconds{5}){
            expect(reactor.run_ready(ns()),"replacement new dispatch");
            const auto out=reactor.outcome(*fresh);
            expect(out&&out->state!=Reactor::State::failed,"replacement new healthy");
            if(out->state==Reactor::State::completed)break;
            const auto wait=driver.wait(reactor,ns());
            expect(wait.state==Driver::State::ready||wait.state==Driver::State::interrupted,"replacement new poll");
        }
        const auto out=reactor.outcome(*fresh);
        expect(out&&out->state==Reactor::State::completed&&new_sink.count==1&&old_sink.count==0,
            "replacement sends only its own packet");
        expect(reactor.detach(*fresh)&&player.stop(100,1000)==0&&mssv_session_active_count()==0,
            "replacement cleanup");
    }
    expect(open_fds()==fd_baseline,"replacement fd baseline restored");
}

void control_wake()
{
    Reactor reactor;
    Driver driver;
    int fds[2]{-1,-1};
    expect(pipe2(fds, O_CLOEXEC) == 0, "control pipe");
    struct Fds {
        int* fd;
        ~Fds() { (void)close(fd[0]); (void)close(fd[1]); }
    } owned{fds};
    const char byte = 1;
    expect(write(fds[1], &byte, 1) == 1, "control event");
    expect(driver.wait(reactor, 0, fds[0]).state == Driver::State::control, "control wake");
    Player player(1, 32000);
    Sink sink;
    const auto token = reactor.attach(player, sink);
    expect(token && driver.wait(reactor, 0, fds[0]).state == Driver::State::control,
        "immediate player does not starve control wake");
    expect(reactor.detach(*token), "detach idle fixture");
}
}
int main(int argc,char** argv)
{
    const std::string_view mode=argc==2?argv[1]:"";
    try {
        if(argc==3){
            const std::string_view count=argv[2];
            if(count=="1")run_fanout<1>(argv[1]);
            else if(count=="4")run_fanout<4>(argv[1]);
            else if(count=="8")run_fanout<8>(argv[1]);
            else return 2;
            return 0;
        }
        if(argc>2||(argc==2&&mode!="--replace-only"&&mode!="--pair-only"))return 2;
        if(mode!="--replace-only"){control_wake();run_pair();}
        if(mode!="--pair-only"){replace_blocked_source();replacement_discards_pending();}
        std::cout << "mssv shared playback poll driver tests: ok\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
