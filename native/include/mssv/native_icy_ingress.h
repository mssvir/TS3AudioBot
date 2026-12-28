// Licensed under OSL-3.0. Owner-serialized, bounded ICY HTTP ingress.
// This adapter does not open sockets or run curl. A future admitted
// multi-handle owner drives the callbacks and decoder on the same thread.
#pragma once
#include "mssv/icy_decoder_input.h"
#include <curl/curl.h>
#include <charconv>
#include <chrono>
#include <optional>
#include <string_view>

namespace mssv {
class NativeIcyIngress final {
public:
    using Clock=std::chrono::steady_clock;
    using Time=Clock::time_point;
    using Generation=std::uint64_t;
    static constexpr std::size_t capacity=32*1024;
    static constexpr std::size_t max_chunk=16*1024;
    static constexpr std::size_t max_headers=8192;
    static constexpr unsigned max_interval=1024*1024;
    enum class State {headers,body,draining,ended,failed};
    enum class Drain {waiting,progress,blocked,ended,failed,stale};
    struct Callback {
        NativeIcyIngress* owner;
        Generation generation;
    };
    explicit NativeIcyIngress(Generation generation,Time now)noexcept
        :generation_(generation),last_progress_(now)
    {if(!generation_)fail();}
    NativeIcyIngress(const NativeIcyIngress&)=delete;
    NativeIcyIngress& operator=(const NativeIcyIngress&)=delete;
    [[nodiscard]] State state()const noexcept{return state_;}
    [[nodiscard]] std::optional<unsigned> interval()const noexcept
    {return headers_complete_?std::optional(interval_):std::nullopt;}
    [[nodiscard]] std::size_t buffered()const noexcept{return size_;}
    [[nodiscard]] std::span<const std::uint8_t> metadata()const noexcept
    {return {metadata_.data(),metadata_size_};}
    [[nodiscard]] bool paused()const noexcept{return paused_;}
    // Header and body callbacks must use a stable generation context until
    // the easy handle is removed. Stale callbacks cannot mutate new state.
    static std::size_t header(char* ptr,std::size_t size,std::size_t count,void* context)noexcept
    {
        auto* c=static_cast<Callback*>(context);
        if(!c||!c->owner||size!=1)return 0;
        return c->owner->on_header(c->generation,{ptr,count},Clock::now())?count:0;
    }
    static std::size_t write(char* ptr,std::size_t size,std::size_t count,void* context)noexcept
    {
        auto* c=static_cast<Callback*>(context);
        if(!c||!c->owner||size!=1)return 0;
        return c->owner->on_body(c->generation,
            {reinterpret_cast<const std::uint8_t*>(ptr),count},Clock::now());
    }
    [[nodiscard]] bool on_header(Generation generation,std::string_view line,Time now)noexcept
    {
        if(generation!=generation_)return false;
        if(state_!=State::headers||line.size()>max_headers-header_bytes_||
            !line.ends_with("\r\n"))return fail();
        header_bytes_+=line.size();
        line.remove_suffix(2);
        if(!std::ranges::all_of(line,[](unsigned char c){return c==9||(c>=32&&c<127);}))return fail();
        if(!status_){
            if(!(line.starts_with("HTTP/1.0 200 ")||line.starts_with("HTTP/1.1 200 ")||
                line=="HTTP/2 200"||line.starts_with("HTTP/2 200 ")))return fail();
            status_=true;last_progress_=now;return true;
        }
        if(line.empty()){
            if(!interval_||!mime_)return fail();
            headers_complete_=true;state_=State::body;last_progress_=now;return true;
        }
        const auto colon=line.find(':');
        if(colon==line.npos||!colon)return fail();
        const auto name=line.substr(0,colon);
        if(!std::ranges::all_of(name,[](char c){return (c>='a'&&c<='z')||
            (c>='A'&&c<='Z')||(c>='0'&&c<='9')||c=='-';}))return fail();
        auto value=line.substr(colon+1);
        while(!value.empty()&&(value.front()==' '||value.front()=='\t'))value.remove_prefix(1);
        while(!value.empty()&&(value.back()==' '||value.back()=='\t'))value.remove_suffix(1);
        if(equal(name,"icy-metaint")){
            if(interval_||value.empty())return fail();
            unsigned n=0;
            const auto parsed=std::from_chars(value.data(),value.data()+value.size(),n);
            if(parsed.ec!=std::errc{}||parsed.ptr!=value.data()+value.size()||!n||n>max_interval)return fail();
            interval_=n;
        }else if(equal(name,"content-type")){
            if(mime_||!equal(value,"audio/mpeg"))return fail();
            mime_=true;
        }else if(equal(name,"content-encoding")){
            if(encoding_||!equal(value,"identity"))return fail();
            encoding_=true;
        }
        return true;
    }
    // CURL_WRITEFUNC_PAUSE means zero bytes consumed. libcurl may replay
    // the complete chunk; no portion is committed until it fits.
    [[nodiscard]] std::size_t on_body(Generation generation,std::span<const std::uint8_t> bytes,Time now)noexcept
    {
        if(generation!=generation_)return 0;
        if(state_!=State::body||bytes.size()>max_chunk){fail();return 0;}
        if(paused_)return CURL_WRITEFUNC_PAUSE;
        if(bytes.size()>capacity-size_){
            paused_=true;last_progress_=now;return CURL_WRITEFUNC_PAUSE;
        }
        const auto tail=(head_+size_)%capacity;
        const auto first=std::min(bytes.size(),capacity-tail);
        std::copy_n(bytes.begin(),first,ring_.begin()+tail);
        std::copy(bytes.begin()+first,bytes.end(),ring_.begin());
        size_+=bytes.size();
        if(!bytes.empty())last_progress_=now;
        return bytes.size();
    }
    // Called outside any curl callback, BEFORE curl_easy_pause(CURLPAUSE_CONT).
    // If the actual resume fails, owner must abort this generation.
    [[nodiscard]] bool take_resume(Generation generation,Time now)noexcept
    {
        if(generation!=generation_||state_!=State::body||!paused_||capacity-size_<max_chunk)return false;
        paused_=false;last_progress_=now;return true;
    }
    [[nodiscard]] bool complete(Generation generation,bool transport_ok)noexcept
    {
        if(generation!=generation_)return false;
        if(!transport_ok||state_!=State::body||paused_)return fail();
        state_=State::draining;return true;
    }
    [[nodiscard]] bool check_timeout(Generation generation,Time now)noexcept
    {
        if(generation!=generation_)return false;
        if(state_==State::failed)return false;
        if(state_==State::ended)return true;
        // Bound both network inactivity and a consumer that stops draining.
        // A transfer owner must continue checking this even while paused.
        if(now<last_progress_||now-last_progress_>=std::chrono::seconds{15})return fail();
        return true;
    }
    void abort(Generation generation)noexcept{if(generation==generation_)fail();}

    // Player must be the already started decoder for THIS generation and
    // interval(). Only one bounded input chunk per owner iteration.
    template<class Player>
    [[nodiscard]] Drain drain(Generation generation,Player& player,Time now)noexcept
    {
        using S=IcyDecoderInput::State;
        if(generation!=generation_)return Drain::stale;
        if(state_==State::failed)return Drain::failed;
        if(state_==State::ended)return Drain::ended;
        if(state_==State::headers)return Drain::waiting;
        if(!check_timeout(generation,now))return Drain::failed;
        const auto flushed=player.flush_icy();
        if(flushed.state==S::failed){fail();return Drain::failed;}
        if(flushed.state==S::blocked)return Drain::blocked;
        if(flushed.state==S::ended){
            if(!finishing_){fail();return Drain::failed;}
            state_=State::ended;return Drain::ended;
        }
        if(size_){
            const auto n=std::min({size_,capacity-head_,IcyDecoderInput::capacity});
            const auto sent=player.feed_icy(std::span<const std::uint8_t>(ring_).subspan(head_,n),
                &observe_metadata,this);
            if(sent.state==S::blocked&&!sent.consumed)return Drain::blocked;
            if(sent.state!=S::accepted||sent.consumed!=n){fail();return Drain::failed;}
            head_=(head_+n)%capacity;size_-=n;
            // Do not let decoder progress mask a stalled upstream while
            // receiving. While paused or draining it is the useful progress.
            if(paused_||state_==State::draining)last_progress_=now;
            return Drain::progress;
        }
        if(state_!=State::draining)return Drain::waiting;
        finishing_=true;
        const auto done=player.finish_icy();
        if(done.state==S::ended){state_=State::ended;return Drain::ended;}
        if(done.state==S::blocked)return Drain::blocked;
        fail();return Drain::failed;
    }
private:
    static bool equal(std::string_view a,std::string_view b)noexcept
    {
        if(a.size()!=b.size())return false;
        for(std::size_t i=0;i<a.size();++i){
            const auto lower=[](char c){return c>='A'&&c<='Z'?static_cast<char>(c+32):c;};
            if(lower(a[i])!=lower(b[i]))return false;
        }
        return true;
    }
    static void observe_metadata(void* context,std::span<const std::uint8_t> bytes)noexcept
    {
        auto& self=*static_cast<NativeIcyIngress*>(context);
        self.metadata_size_=std::min(bytes.size(),self.metadata_.size());
        std::copy_n(bytes.begin(),self.metadata_size_,self.metadata_.begin());
    }
    bool fail()noexcept
    {
        state_=State::failed;head_=size_=metadata_size_=0;paused_=false;
        return false;
    }
    const Generation generation_;
    Time last_progress_;
    State state_=State::headers;
    std::array<std::uint8_t,capacity> ring_{};
    std::array<std::uint8_t,255*16> metadata_{};
    std::size_t head_=0,size_=0,metadata_size_=0,header_bytes_=0;
    unsigned interval_=0;
    bool status_=false,mime_=false,encoding_=false,headers_complete_=false,paused_=false,finishing_=false;
};
}
