// Licensed under OSL-3.0. R125 one-segment, nonblocking decoder stdin owner.
// No curl dependency, network access, worker or per-decoder input thread.
#pragma once
#include "mssv/native_ffmpeg_process.h"
#include <array>
#include <csignal>
#include <fcntl.h>
#include <pthread.h>
#include <sys/stat.h>
#include <time.h>

namespace mssv {
class HlsDecoderInput final {
public:
    using Descriptor=audio::FfmpegDescriptor;
    using Format=audio::FfmpegFileFormat;
    static constexpr std::size_t chunk_size=4096,segment_cap=1024*1024,init_cap=512*1024;
    enum class Stage {accepted,busy,stale,reset_required,invalid,closed};
    enum class State {idle,progress,blocked,segment_done,ended,failed,stale};
    struct Result {State state;std::size_t written=0;int error=0;};
    HlsDecoderInput(Descriptor input,std::uint64_t generation,Format format,std::uint64_t discontinuity)noexcept
        :input_(std::move(input)),generation_(generation),format_(format),discontinuity_(discontinuity)
    {
        if(!input_||!generation||(format!=Format::mpegts&&format!=Format::m4a)){(void)fail(EINVAL);return;}
        const auto flags=fcntl(input_.get(),F_GETFL);
        if(flags<0||fcntl(input_.get(),F_SETFL,flags|O_NONBLOCK)<0)(void)fail(errno);
    }
    HlsDecoderInput(const HlsDecoderInput&)=delete;
    HlsDecoderInput& operator=(const HlsDecoderInput&)=delete;
    [[nodiscard]] bool valid()const noexcept{return input_&&!error_;}
    [[nodiscard]] bool ended()const noexcept{return !input_&&!error_;}
    [[nodiscard]] int writable_fd()const noexcept{return media_&&valid()?input_.get():-1;}

    // Descriptor ownership moves only on acceptance. Caller has already
    // admitted container bytes and binds the segment to the cursor ticket.
    // A changed discontinuity requires stopping/replacing this decoder;
    // never concatenate an unrelated init section into the existing demuxer.
    [[nodiscard]] Stage stage(std::uint64_t generation,std::uint64_t sequence,std::uint64_t discontinuity,
        Descriptor& init,Descriptor& media)noexcept
    {
        if(generation!=generation_)return Stage::stale;
        if(!valid())return Stage::closed;
        if(media_)return Stage::busy;
        if(discontinuity!=discontinuity_)return Stage::reset_required;
        if(sequence==std::numeric_limits<std::uint64_t>::max()||
            (next_&&sequence!=*next_))return Stage::invalid;
        const bool need_init=format_==Format::m4a&&!next_;
        if(static_cast<bool>(init)!=need_init||!media||media.get()==input_.get()||
            (init&&(init.get()==media.get()||init.get()==input_.get())))return Stage::invalid;
        const auto media_size=sealed_size(media.get(),segment_cap);
        const auto init_size=init?sealed_size(init.get(),init_cap):std::optional<std::size_t>{0};
        if(!media_size||!init_size)return Stage::invalid;
        init_=std::move(init);media_=std::move(media);init_size_=*init_size;media_size_=*media_size;
        sequence_=sequence;offset_=buffer_size_=buffer_offset_=0;
        return Stage::accepted;
    }
    // One pread and one nonblocking write at most per call. Retain the
    // exact unwritten suffix and descriptor on EAGAIN/short write.
    [[nodiscard]] Result pump(std::uint64_t generation)noexcept
    {
        if(generation!=generation_)return {State::stale};
        if(error_)return {State::failed,0,error_};
        if(!input_)return {State::ended};
        if(!media_)return {State::idle};
        auto& current=init_?init_:media_;
        const auto size=init_?init_size_:media_size_;
        if(buffer_offset_==buffer_size_){
            const auto count=std::min(buffer_.size(),size-offset_);
            const auto n=pread(current.get(),buffer_.data(),count,static_cast<off_t>(offset_));
            if(n<0){if(errno==EINTR)return {State::blocked};return fail(errno);}
            if(n<=0||static_cast<std::size_t>(n)>count)return fail(EIO);
            buffer_size_=static_cast<std::size_t>(n);buffer_offset_=0;
        }
        const auto n=write_no_sigpipe(input_.get(),buffer_.data()+buffer_offset_,buffer_size_-buffer_offset_);
        if(n<0){
            if(errno==EINTR||errno==EAGAIN||errno==EWOULDBLOCK)return {State::blocked};
            return fail(errno);
        }
        if(!n||static_cast<std::size_t>(n)>buffer_size_-buffer_offset_)return fail(EIO);
        const auto written=static_cast<std::size_t>(n);
        buffer_offset_+=written;offset_+=written;
        if(offset_==size){
            const bool was_init=static_cast<bool>(init_);
            current.reset();offset_=buffer_size_=buffer_offset_=0;
            if(was_init)return {State::progress,written};
            next_=sequence_+1;return {State::segment_done,written};
        }
        return {State::progress,written};
    }
    [[nodiscard]] Result finish(std::uint64_t generation)noexcept
    {
        if(generation!=generation_)return {State::stale};
        if(error_)return {State::failed,0,error_};
        if(media_)return {State::blocked};
        input_.reset();return {State::ended};
    }
private:
    static std::optional<std::size_t> sealed_size(int fd,std::size_t cap)noexcept
    {
        struct stat st{};
        const auto flags=fcntl(fd,F_GETFL),seals=fcntl(fd,F_GET_SEALS);
        constexpr auto required=F_SEAL_WRITE|F_SEAL_GROW|F_SEAL_SHRINK|F_SEAL_SEAL;
        if(flags<0||(flags&O_ACCMODE)!=O_RDONLY||seals<0||(seals&required)!=required||
            fstat(fd,&st)!=0||!S_ISREG(st.st_mode)||st.st_size<=0||
            static_cast<std::uintmax_t>(st.st_size)>cap)return {};
        return static_cast<std::size_t>(st.st_size);
    }
    static ssize_t write_no_sigpipe(int fd,const void* bytes,std::size_t count)noexcept
    {
        sigset_t mask,old,pending;
        if(sigemptyset(&mask)!=0||sigaddset(&mask,SIGPIPE)!=0)return -1;
        const int blocked=pthread_sigmask(SIG_BLOCK,&mask,&old);
        if(blocked){errno=blocked;return -1;}
        if(sigpending(&pending)!=0){
            const auto e=errno;(void)pthread_sigmask(SIG_SETMASK,&old,nullptr);errno=e;return -1;
        }
        const bool already_pending=sigismember(&pending,SIGPIPE)==1;
        const auto n=write(fd,bytes,count);const auto e=errno;
        if(n<0&&e==EPIPE&&!already_pending){
            const timespec zero{0,0};
            while(sigtimedwait(&mask,nullptr,&zero)<0&&errno==EINTR){}
        }
        const auto restored=pthread_sigmask(SIG_SETMASK,&old,nullptr);
        if(restored){errno=restored;return -1;}
        errno=e;return n;
    }
    Result fail(int error)noexcept
    {
        error_=error?error:EIO;init_.reset();media_.reset();input_.reset();
        return {State::failed,0,error_};
    }
    Descriptor input_,init_,media_;
    const std::uint64_t generation_;
    const Format format_;
    const std::uint64_t discontinuity_;
    std::optional<std::uint64_t> next_;
    std::uint64_t sequence_=0;
    std::size_t init_size_=0,media_size_=0,offset_=0,buffer_size_=0,buffer_offset_=0;
    std::array<char,chunk_size> buffer_{};
    int error_=0;
};
}
