// Licensed under the Open Software License v. 3.0.
#pragma once
#include "mssv/icy_framer.h"
#include <array>
#include <cerrno>
#include <csignal>
#include <fcntl.h>
#include <pthread.h>
#include <time.h>
#include <unistd.h>

namespace mssv {
// Single-owner ICY input adapter for an actual decoder stdin descriptor.
// No per-frame allocations or worker thread. A caller must poll writable_fd()
// before retrying a blocked chunk. Never pass a larger-than-capacity chunk.
// SIGPIPE is handled per write, without changing process-wide dispositions.
class IcyDecoderInput final {
public:
    static constexpr std::size_t capacity = 4096;
    enum class State { accepted, blocked, ended, failed };
    struct Result { State state; std::size_t consumed = 0; int error = 0; };
    using Metadata = void(*)(void*,std::span<const std::uint8_t>) noexcept;

    IcyDecoderInput(int owned_fd,std::uint32_t interval) noexcept : fd_(owned_fd), framer_(interval) {
        if (fd_<0 || !interval) { (void)fail(EINVAL); return; }
        const int flags=fcntl(fd_,F_GETFL);
        if(flags<0||fcntl(fd_,F_SETFL,flags|O_NONBLOCK)<0)(void)fail(errno);
    }
    ~IcyDecoderInput(){close_fd();}
    IcyDecoderInput(const IcyDecoderInput&)=delete;
    IcyDecoderInput& operator=(const IcyDecoderInput&)=delete;
    [[nodiscard]] bool valid() const noexcept {return fd_>=0 && !error_;}
    [[nodiscard]] int writable_fd() const noexcept {return offset_!=size_?fd_:-1;}

    // A chunk is consumed entirely, or not at all when backpressured.
    // Metadata callbacks are observations only and must not reenter.
    [[nodiscard]] Result feed(std::span<const std::uint8_t> bytes,Metadata metadata=nullptr,void* context=nullptr) noexcept {
        if(error_)return {State::failed,0,error_};
        if(finishing_||fd_<0)return {State::ended};
        if(bytes.size()>capacity)return fail(EMSGSIZE);
        const auto prior=flush();
        if(prior.state==State::failed||prior.state==State::blocked)return prior;
        if(!framer_.feed(bytes,[&](auto audio){
            if(audio.size()>buffer_.size()-size_)return false;
            std::copy(audio.begin(),audio.end(),buffer_.begin()+size_);
            size_+=audio.size();return true;
        },[&](auto value){if(metadata)metadata(context,value);return true;}))return fail(EPROTO);
        auto out=flush();
        if(out.state!=State::failed){out.state=State::accepted;out.consumed=bytes.size();}
        return out;
    }

    [[nodiscard]] Result finish() noexcept {
        if(error_)return {State::failed,0,error_};
        if(!finishing_){
            if(!framer_.finish())return fail(EPROTO);
            finishing_=true;
        }
        return flush();
    }
    [[nodiscard]] Result flush() noexcept {
        if(error_)return {State::failed,0,error_};
        if(fd_<0)return {State::ended};
        if(offset_!=size_){
            const auto n=write_without_sigpipe(fd_,buffer_.data()+offset_,size_-offset_);
            if(n<0){
                if(errno==EAGAIN||errno==EWOULDBLOCK||errno==EINTR)return {State::blocked};
                return fail(errno);
            }
            if(n==0)return fail(EIO);
            offset_+=static_cast<std::size_t>(n);
            if(offset_!=size_)return {State::blocked};
        }
        offset_=size_=0;
        if(finishing_){close_fd();return {State::ended};}
        return {State::accepted};
    }
    [[nodiscard]] Result abort(int error=ECANCELED) noexcept {return fail(error);}

private:
    static ssize_t write_without_sigpipe(int fd,const void* bytes,std::size_t count) noexcept {
        sigset_t mask,old,pending;
        if(sigemptyset(&mask)!=0||sigaddset(&mask,SIGPIPE)!=0)return -1;
        const int blocked=pthread_sigmask(SIG_BLOCK,&mask,&old);
        if(blocked){errno=blocked;return -1;}
        if(sigpending(&pending)!=0){
            const int err=errno;(void)pthread_sigmask(SIG_SETMASK,&old,nullptr);errno=err;return -1;
        }
        const bool already_pending=sigismember(&pending,SIGPIPE)==1;
        const auto result=::write(fd,bytes,count);
        const int err=errno;
        if(result<0&&err==EPIPE&&!already_pending){
            const timespec wait{0,0};
            while(sigtimedwait(&mask,nullptr,&wait)<0&&errno==EINTR){}
        }
        const int restored=pthread_sigmask(SIG_SETMASK,&old,nullptr);
        if(restored){errno=restored;return -1;}
        errno=err;
        return result;
    }
    void close_fd() noexcept {if(fd_>=0){(void)close(fd_);fd_=-1;}}
    Result fail(int error) noexcept {
        error_=error?error:EIO;framer_.abort();close_fd();return {State::failed,0,error_};
    }
    int fd_;
    IcyFramer framer_;
    std::array<std::uint8_t,capacity> buffer_{};
    std::size_t offset_=0,size_=0;
    bool finishing_=false;
    int error_=0;
};
}
