// TS3AudioBot / TSLib contributors. Licensed under OSL-3.0.
#pragma once
#include "mssv/native_audio_pipes.h"
#include <limits>
#include <chrono>
#include <cmath>
namespace mssv::audio {
// General PCM byte clock for the passive graph. The production packet
// reactor retains its separate transport-accepted AudioPlayoutClock.
// Caller supplies monotonic milliseconds, not wall-clock time.
class PreciseAudioTimer {
    SampleInfo info_;
    std::uint64_t rate_=0,bytes_=0,started_=0,stopped_=0,last_=0;
    double offset_=0.;
    bool running_=false,seen_=false;
    bool observe(std::uint64_t now)noexcept{
        if(!rate_||(seen_&&now<last_))return false;
        last_=now;seen_=true;return true;
    }
public:
    explicit PreciseAudioTimer(SampleInfo info)noexcept:info_(info){
        if(info.sample_rate>0&&(info.channels==1||info.channels==2)&&
            (info.bits_per_sample==8||info.bits_per_sample==16||info.bits_per_sample==24||info.bits_per_sample==32))
            rate_=static_cast<std::uint64_t>(info.sample_rate)*(info.bits_per_sample/8)*info.channels;
    }
    bool valid()const noexcept{return rate_!=0;}
    SampleInfo sample_info()const noexcept{return info_;}
    std::uint64_t bytes_per_second()const noexcept{return rate_;}
    bool running()const noexcept{return running_;}
    double position()const noexcept{return rate_?offset_+static_cast<double>(bytes_)/static_cast<double>(rate_):0.;}
    bool set_offset(double seconds)noexcept{
        if(!std::isfinite(seconds)||seconds<0.)return false;
        offset_=seconds;return true;
    }
    bool start(std::uint64_t now)noexcept{
        if(!observe(now))return false;
        bytes_=0;started_=stopped_=now;running_=true;return true;
    }
    bool stop(std::uint64_t now)noexcept{
        if(!observe(now))return false;
        if(running_){stopped_=now;running_=false;}
        return true;
    }
    void reset()noexcept{bytes_=0;offset_=0.;}
    bool push_bytes(std::size_t count)noexcept{
        if(!valid()||count>std::numeric_limits<std::uint64_t>::max()-bytes_)return false;
        bytes_+=count;return true;
    }
    std::optional<double> remaining(std::uint64_t now)noexcept{
        if(!observe(now))return {};
        auto elapsed=(running_?now:stopped_)-started_;
        return static_cast<double>(bytes_)/static_cast<double>(rate_)-static_cast<double>(elapsed)/1000.;
    }
    bool reset_remote_buffer(std::uint64_t now)noexcept{
        if(!observe(now))return false;
        auto next=position();if(!set_offset(next))return false;
        return start(now);
    }
};
// No per-pipe thread or sleep loop. The serialized reactor schedules
// bounded read ticks. Reads must be nonblocking (or delegated by owner).
// A zero read is an idle observation, not an instruction to busy-spin.
class PreciseTimedPipe final:public ActiveConsumer,public ActiveProducer {
    PreciseAudioTimer timer_;
    std::vector<std::uint8_t> buffer_;
    std::uint64_t interval_ms_=5,buffer_ms_=20;
    bool paused_=true,failed_=false;
public:
    enum class State {waiting,progress,idle,paused,failed};
    struct Tick {State state;std::size_t bytes;std::optional<std::uint64_t> next_ms;};
    explicit PreciseTimedPipe(SampleInfo info):timer_(info),buffer_(960*4){}
    const PreciseAudioTimer& timer()const noexcept{return timer_;}
    bool configure(std::uint64_t buffer_ms,std::uint64_t interval_ms,std::size_t read_size){
        if(!buffer_ms||buffer_ms>1000||!interval_ms||interval_ms>1000||!read_size||read_size>MSSV_PCM_MAX_BYTES)return false;
        const auto info=timer_.sample_info();
        if(!timer_.valid()||read_size%(static_cast<std::size_t>(info.channels)*(info.bits_per_sample/8)))return false;
        buffer_.resize(read_size);buffer_ms_=buffer_ms;interval_ms_=interval_ms;return true;
    }
    bool set_paused(bool value,std::uint64_t now)noexcept{
        if(failed_)return false;
        if(value==paused_)return true;
        if(value){
            if(!timer_.stop(now)||!timer_.set_offset(timer_.position()))return false;
            // Keep the accumulated position once, then discard remote lead.
            if(!timer_.start(now)||!timer_.stop(now))return false;
        }else if(!timer_.start(now))return false;
        paused_=value;return true;
    }
    bool reset(std::uint64_t now,double position=0.)noexcept{
        if(!std::isfinite(position)||position<0.||!timer_.start(now))return false;
        if(!timer_.set_offset(position))return false;
        if(paused_&&!timer_.stop(now))return false;
        failed_=false;return true;
    }
    Tick tick(std::uint64_t now){
        if(failed_||!timer_.valid())return {State::failed,0,{}};
        if(paused_)return {State::paused,0,{}};
        if(now>std::numeric_limits<std::uint64_t>::max()-interval_ms_)return fail(0);
        const auto next=now+interval_ms_;
        if(!in()||!out())return {State::idle,0,next};
        std::size_t sent=0;
        for(unsigned i=0;i<32;++i){
            auto remain=timer_.remaining(now);if(!remain)return fail(sent);
            if(*remain>=static_cast<double>(buffer_ms_)/1000.)return {sent?State::progress:State::waiting,sent,next};
            auto r=in()->read(buffer_);
            const auto info=timer_.sample_info();
            const auto frame=static_cast<std::size_t>(info.channels)*(info.bits_per_sample/8);
            if(!r.success||r.bytes>buffer_.size()||r.bytes%frame)return fail(sent);
            if(!r.bytes)return {sent?State::progress:State::idle,sent,next};
            if(*remain<0.&&!timer_.reset_remote_buffer(now))return fail(sent);
            try{
                if(!out()->write(std::span{buffer_}.first(r.bytes),r.meta?&*r.meta:nullptr))return fail(sent);
            }catch(...){failed_=true;throw;}
            if(!timer_.push_bytes(r.bytes))return fail(sent);
            sent+=r.bytes;
        }
        return {State::progress,sent,next};
    }
private:
    Tick fail(std::size_t sent)noexcept{failed_=true;return {State::failed,sent,{}};}
};
}
