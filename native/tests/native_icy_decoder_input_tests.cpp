#include "mssv/native_playback_session.h"
#include <cassert>
#include <chrono>
#include <iostream>
#include <poll.h>
#include <string>
#include <stdexcept>
#include <vector>

using mssv::NativePlaybackSession;
using mssv::IcyDecoderInput;
using Clock=std::chrono::steady_clock;

void require(bool ok,const char* message){if(!ok)throw std::runtime_error(message);}
std::uint64_t ns(Clock::time_point start){
    return static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now()-start).count());
}
int main(int argc,char** argv){
    try{
        require(argc==2,"FFmpeg executable required");
        const char* args[]={"-hide_banner","-nostdin","-loglevel","error","-threads","1","-f","s16le","-ar","48000","-ac","1","-i","pipe:0","-map","0:a:0","-vn","-ac","1","-ar","48000","-threads","1","-acodec","pcm_s16le","-f","s16le","pipe:1"};
        constexpr std::uint32_t count=sizeof(args)/sizeof(args[0]);
        NativePlaybackSession p(1,32000);
        require(p.start_icy(argv[1],args,count,1920).status==MSSV_SESSION_STARTED,"start actual decoder");
        // Two 20ms PCM frames. A complete metadata block splits them.
        std::vector<std::uint8_t> wire(1920,0);
        wire.push_back(1);wire.insert(wire.end(),{'t','i','t','l','e'});wire.resize(1937,0);
        wire.resize(3857,0);wire.push_back(0);
        std::string meta;
        auto observe=[](void* ctx,std::span<const std::uint8_t> bytes) noexcept {
            // Fixture metadata is short; production callback must be bounded.
            try{static_cast<std::string*>(ctx)->assign(bytes.begin(),bytes.end());}catch(...){}
        };
        const auto sent=p.feed_icy(wire,observe,&meta);
        require(sent.state==IcyDecoderInput::State::accepted&&sent.consumed==wire.size(),"wire consumed");
        require(meta=="title","metadata not delivered as audio");
        auto eof=p.finish_icy();
        NativePlaybackSession::Packet packet;
        unsigned packets=0;bool completed=false;
        const auto start=Clock::now();
        while(Clock::now()-start<std::chrono::seconds(6)){
            if(eof.state==IcyDecoderInput::State::blocked)eof=p.flush_icy();
            require(eof.state!=IcyDecoderInput::State::failed,"decoder input failed");
            auto step=p.tick(ns(start),packet);
            if(step.action==NativePlaybackSession::Action::packet){require(packet.size>0,"empty packet");++packets;}
            if(step.action==NativePlaybackSession::Action::failed)throw std::runtime_error("decoder failed");
            if(step.action==NativePlaybackSession::Action::completed){completed=true;require(step.discarded_tail==0,"partial PCM");break;}
            if(step.immediate)continue;
            pollfd descriptors[2]{{step.read_fd,POLLIN,0},{p.icy_writable_fd(),POLLOUT,0}};
            require(poll(descriptors,2,10)>=0||errno==EINTR,"poll failed");
        }
        require(completed&&packets==2&&eof.state==IcyDecoderInput::State::ended,"actual decoder packet count/EOF");
        require(p.stop(100,1000)==0&&mssv_session_active_count()==0,"clean session retirement");
        // Truncated metadata is terminal, and must close decoder input rather
        // than resume at a guessed boundary. Explicit stop reaps the child.
        require(p.start_icy(argv[1],args,count,4).status==MSSV_SESSION_STARTED,"start truncated fixture");
        const std::uint8_t partial[]{1,2,3,4,1,5};
        require(p.feed_icy(partial).state==IcyDecoderInput::State::accepted,"partial accepted");
        require(p.finish_icy().state==IcyDecoderInput::State::failed,"truncated metadata accepted");
        require(p.stop(100,1000)==0&&mssv_session_active_count()==0,"fault cleanup");
        // Broken pipe is an error, not a process-wide SIGPIPE termination.
        int fds[2];require(pipe(fds)==0,"pipe");close(fds[0]);
        IcyDecoderInput broken(fds[1],4);
        const std::uint8_t data[]{1,2,3,4,0};
        auto failure=broken.feed(data);
        require(failure.state==IcyDecoderInput::State::failed&&failure.error==EPIPE,"SIGPIPE handling");
        std::cout<<"NATIVE_ICY_DECODER_INPUT_PASS\n";
    }catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
}
