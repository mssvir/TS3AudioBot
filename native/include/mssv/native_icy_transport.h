// Licensed under OSL-3.0. Single-owner, pinned HTTPS ICY transport.
#pragma once
#include "mssv/native_icy_ingress.h"
#include "mssv/native_remote_media.h"
#include <poll.h>
#include <limits>

namespace mssv {
class NativeIcyTransport final {
public:
    using Time=NativeIcyIngress::Time;
    using Clock=NativeIcyIngress::Clock;
    using Generation=NativeIcyIngress::Generation;
    static constexpr std::size_t max_fds=8;
    enum class Result {active,eof,retry,failed};
    struct Round {
        Generation generation=0;
        std::array<pollfd,max_fds> fds{};
        std::array<std::uint64_t,max_fds> serials{};
        std::size_t count=0;
        [[nodiscard]] std::span<pollfd> poll_fds()noexcept{return std::span(fds).first(count);}
    };
    // Same exact URL, host and public IPv4 policy as finite media.
    // The initial live profile deliberately requires a .mp3 path.
    [[nodiscard]] static std::optional<audio::NativeRemoteMedia> admit_profile(std::string_view source)
    {
        if(!source.starts_with("icy "))return {};
        auto admitted=audio::NativeRemoteMedia::admit_profile("remote "+std::string(source.substr(4)));
        if(!admitted||admitted->format()!=audio::FfmpegFileFormat::mp3)return {};
        return admitted;
    }
    explicit NativeIcyTransport(Generation generation,Time now)
        :ingress_(generation,now),callback_{&ingress_,generation},generation_(generation){}
    NativeIcyTransport(const NativeIcyTransport&)=delete;
    NativeIcyTransport& operator=(const NativeIcyTransport&)=delete;
    ~NativeIcyTransport(){close();}
    [[nodiscard]] NativeIcyIngress& ingress()noexcept{return ingress_;}
    [[nodiscard]] Result result()const noexcept{return result_;}
    // curl_global_init must enclose this object; adding the easy handle
    // schedules a timer. Only dispatch() drives actual network I/O.
    [[nodiscard]] bool start(const audio::NativeRemoteMedia& admitted)
    {
        if(multi_||easy_||result_!=Result::active||!generation_||
            admitted.format()!=audio::FfmpegFileFormat::mp3)return false;
        multi_=curl_multi_init();easy_=curl_easy_init();
        if(!multi_||!easy_)return fail();
        const auto pin=admitted.host()+":443:"+admitted.ip();
        if(!append(pins_,pin.c_str())||!append(headers_,"Icy-MetaData: 1")||
            !append(headers_,"Accept-Encoding: identity"))return fail();
        const auto set=[&](CURLoption key,auto value){return curl_easy_setopt(easy_,key,value)==CURLE_OK;};
        if(!set(CURLOPT_URL,admitted.url().c_str())||!set(CURLOPT_RESOLVE,pins_)||
            !set(CURLOPT_HTTPHEADER,headers_)||!set(CURLOPT_PROXY,"")||
            !set(CURLOPT_FOLLOWLOCATION,0L)||!set(CURLOPT_NOSIGNAL,1L)||
            !set(CURLOPT_SSL_VERIFYPEER,1L)||!set(CURLOPT_SSL_VERIFYHOST,2L)||
            !set(CURLOPT_HTTP_VERSION,static_cast<long>(CURL_HTTP_VERSION_1_1))||
            !set(CURLOPT_IPRESOLVE,static_cast<long>(CURL_IPRESOLVE_V4))||
            !set(CURLOPT_CONNECTTIMEOUT_MS,10000L)||
            !set(CURLOPT_HTTP_CONTENT_DECODING,0L)||
            !set(CURLOPT_BUFFERSIZE,static_cast<long>(NativeIcyIngress::max_chunk))||
            !set(CURLOPT_USERAGENT,"TS3AudioBot/native")||
            !set(CURLOPT_HEADERFUNCTION,&NativeIcyIngress::header)||
            !set(CURLOPT_HEADERDATA,&callback_)||
            !set(CURLOPT_WRITEFUNCTION,&NativeIcyIngress::write)||
            !set(CURLOPT_WRITEDATA,&callback_))return fail();
        if(curl_multi_setopt(multi_,CURLMOPT_SOCKETFUNCTION,&socket_event)!=CURLM_OK||
            curl_multi_setopt(multi_,CURLMOPT_SOCKETDATA,this)!=CURLM_OK||
            curl_multi_setopt(multi_,CURLMOPT_TIMERFUNCTION,&timer_event)!=CURLM_OK||
            curl_multi_setopt(multi_,CURLMOPT_TIMERDATA,this)!=CURLM_OK||
            curl_multi_setopt(multi_,CURLMOPT_MAX_TOTAL_CONNECTIONS,1L)!=CURLM_OK||
            curl_multi_add_handle(multi_,easy_)!=CURLM_OK)return fail();
        added_=true;
        return true;
    }
    [[nodiscard]] Round prepare(Time now,int& wait_ms)const noexcept
    {
        Round round{};round.generation=generation_;
        if(!added_||result_!=Result::active)return round;
        for(const auto& socket:sockets_)if(socket.fd>=0){
            round.fds[round.count]={socket.fd,socket.events,0};
            round.serials[round.count++]=socket.serial;
        }
        if(timer_){
            const auto delta=*timer_>now?*timer_-now:Time::duration::zero();
            const auto ms=std::chrono::ceil<std::chrono::milliseconds>(delta).count();
            wait_ms=static_cast<int>(std::min<std::int64_t>(wait_ms,ms));
        }
        return round;
    }
    // Called after the common poll and transport/channel policy. A socket
    // removed/reused by an earlier action invalidates its captured serial.
    void dispatch(const Round& round,Time now)noexcept
    {
        if(round.generation!=generation_||result_!=Result::active||!added_)return;
        if(!ingress_.check_timeout(generation_,now)){terminate(Result::retry);return;}
        for(std::size_t i=0;i<round.count&&result_==Result::active;++i){
            const auto& fd=round.fds[i];
            if(!fd.revents||!current(fd.fd,round.serials[i]))continue;
            int events=0;
            if(fd.revents&POLLIN)events|=CURL_CSELECT_IN;
            if(fd.revents&POLLOUT)events|=CURL_CSELECT_OUT;
            if(fd.revents&(POLLERR|POLLHUP|POLLNVAL))events|=CURL_CSELECT_ERR;
            if(events)action(fd.fd,events);
        }
        if(result_==Result::active&&timer_&&Clock::now()>=*timer_)action(CURL_SOCKET_TIMEOUT,0);
    }
    void resume(Time now)noexcept
    {
        if(result_!=Result::active||!added_||!ingress_.take_resume(generation_,now))return;
        if(curl_easy_pause(easy_,CURLPAUSE_CONT)!=CURLE_OK){terminate(Result::failed);return;}
        collect();
    }
private:
    struct Socket {int fd=-1;short events=0;std::uint64_t serial=0;};
    static bool append(curl_slist*& list,const char* text)noexcept
    {
        auto* next=curl_slist_append(list,text);
        if(!next)return false;
        list=next;return true;
    }
    static int socket_event(CURL*,curl_socket_t fd,int action,void* context,void*)noexcept
    {
        auto& self=*static_cast<NativeIcyTransport*>(context);
        if(action==CURL_POLL_REMOVE||action==CURL_POLL_NONE){
            for(auto& slot:self.sockets_)if(slot.fd==fd){slot=Socket{};break;}
            return 0;
        }
        if(fd<0||self.serial_==std::numeric_limits<std::uint64_t>::max())return -1;
        short events=0;
        if(action==CURL_POLL_IN||action==CURL_POLL_INOUT)events|=POLLIN;
        if(action==CURL_POLL_OUT||action==CURL_POLL_INOUT)events|=POLLOUT;
        if(!events)return -1;
        for(auto& slot:self.sockets_)if(slot.fd==fd){
            slot.events=events;slot.serial=++self.serial_;return 0;
        }
        for(auto& slot:self.sockets_)if(slot.fd<0){
            slot={fd,events,++self.serial_};return 0;
        }
        return -1;
    }
    static int timer_event(CURLM*,long ms,void* context)noexcept
    {
        auto& self=*static_cast<NativeIcyTransport*>(context);
        if(ms<0)self.timer_.reset();
        else self.timer_=Clock::now()+std::chrono::milliseconds(std::min(ms,60000L));
        return 0;
    }
    [[nodiscard]] bool current(int fd,std::uint64_t serial)const noexcept
    {
        return std::ranges::any_of(sockets_,[&](const auto& slot){return slot.fd==fd&&slot.serial==serial;});
    }
    void action(curl_socket_t fd,int events)noexcept
    {
        int running=0;
        if(curl_multi_socket_action(multi_,fd,events,&running)!=CURLM_OK){terminate(Result::failed);return;}
        collect();
    }
    void collect()noexcept
    {
        int remaining=0;
        while(auto* msg=curl_multi_info_read(multi_,&remaining)){
            if(msg->msg!=CURLMSG_DONE||msg->easy_handle!=easy_)continue;
            const auto code=msg->data.result;
            if(code==CURLE_OK&&ingress_.complete(generation_,true)){
                result_=Result::eof;close();return;
            }
            const bool retry=ingress_.state()!=NativeIcyIngress::State::failed&&
                (code==CURLE_RECV_ERROR||code==CURLE_SEND_ERROR||code==CURLE_OPERATION_TIMEDOUT||
                    code==CURLE_COULDNT_CONNECT||code==CURLE_GOT_NOTHING||code==CURLE_PARTIAL_FILE);
            terminate(retry?Result::retry:Result::failed);return;
        }
    }
    void close()noexcept
    {
        if(added_){(void)curl_multi_remove_handle(multi_,easy_);added_=false;}
        if(easy_){curl_easy_cleanup(easy_);easy_=nullptr;}
        if(multi_){curl_multi_cleanup(multi_);multi_=nullptr;}
        curl_slist_free_all(pins_);pins_=nullptr;
        curl_slist_free_all(headers_);headers_=nullptr;
        sockets_={};timer_.reset();
    }
    void terminate(Result result)noexcept{result_=result;ingress_.abort(generation_);close();}
    bool fail()noexcept{terminate(Result::failed);return false;}
    NativeIcyIngress ingress_;
    NativeIcyIngress::Callback callback_;
    const Generation generation_;
    CURLM* multi_=nullptr;
    CURL* easy_=nullptr;
    curl_slist* pins_=nullptr;
    curl_slist* headers_=nullptr;
    std::array<Socket,max_fds> sockets_{};
    std::optional<Time> timer_;
    std::uint64_t serial_=0;
    Result result_=Result::active;
    bool added_=false;
};
}
