// TS3AudioBot contributors. Licensed under OSL-3.0.
#pragma once
#include "mssv/native_ffmpeg_arguments.h"
#include "mssv/process_session.h"
#include <cerrno>
#include <memory>
#include <mutex>
#include <unistd.h>
#include <utility>
namespace mssv::audio {
// Caller serializes lifecycle. Recipients own transferred descriptors,
// handle SIGPIPE/EPIPE and coordinate cancellation of blocking I/O.
class FfmpegDescriptor {
    int fd_=-1;
public:
    explicit FfmpegDescriptor(int fd=-1)noexcept:fd_(fd){}
    ~FfmpegDescriptor(){reset();}
    FfmpegDescriptor(const FfmpegDescriptor&)=delete;
    FfmpegDescriptor& operator=(const FfmpegDescriptor&)=delete;
    FfmpegDescriptor(FfmpegDescriptor&& other)noexcept:fd_(other.release()){}
    FfmpegDescriptor& operator=(FfmpegDescriptor&& other)noexcept{
        if(this!=&other){reset();fd_=other.release();}return *this;
    }
    int get()const noexcept{return fd_;}
    int release()noexcept{return std::exchange(fd_,-1);}
    void reset()noexcept{if(fd_>=0)(void)::close(fd_);fd_=-1;}
    explicit operator bool()const noexcept{return fd_>=0;}
};
// Exclusive input custody returned by a worker that determines its admitted
// container only after receiving and checking the bounded media response.
struct PreparedMediaFile {
    FfmpegDescriptor input;
    FfmpegFileFormat format=FfmpegFileFormat::wav;
    int error=0;
};
class NativeFfmpegProcess {
    using Handle=std::unique_ptr<mssv_process_session,decltype(&mssv_session_destroy)>;
    Handle session_{nullptr,&mssv_session_destroy};
    FfmpegDescriptor input_,output_;
    bool attempted_=false,duration_delivered_=false;
    // Adapter-local process-wide cleanup fence. Other ABI callers must
    // be unified under this policy during lifecycle integration.
    inline static std::mutex admission_;
    inline static bool blocked_=false;
public:
    struct Start {std::int32_t status,error;std::uint32_t retry_ms;};
    struct Poll {bool valid,exited;std::optional<std::int64_t> duration_ms;};
    NativeFfmpegProcess()=default;
    NativeFfmpegProcess(const NativeFfmpegProcess&)=delete;
    NativeFfmpegProcess& operator=(const NativeFfmpegProcess&)=delete;
    ~NativeFfmpegProcess(){(void)stop();}
    static bool preflight()noexcept{return mssv_session_abi_version()==MSSV_SESSION_ABI_VERSION;}
    static int configure_limit(std::uint32_t limit)noexcept{
        std::lock_guard lock(admission_);
        return blocked_||!preflight()?EIO:mssv_session_configure_limit(limit);
    }
    Start start(const std::string& executable,std::span<const std::string> args){
        if(attempted_)return {MSSV_SESSION_SPAWN_FAILED,EBUSY,0};
        attempted_=true;
        if(!ffmpeg_valid_argv(executable,args))return {MSSV_SESSION_INVALID_ARGUMENT,EINVAL,0};
        std::vector<const char*> argv;argv.reserve(args.size());
        for(const auto& a:args)argv.push_back(a.c_str());
        std::lock_guard lock(admission_);
        if(blocked_||!preflight())return {MSSV_SESSION_SPAWN_FAILED,EIO,0};
        mssv_process_session* raw=nullptr;Start r{};
        r.status=mssv_session_open(executable.c_str(),argv.data(),static_cast<std::uint32_t>(argv.size()),&raw,&r.error,&r.retry_ms);
        session_.reset(raw);
        if(r.status!=MSSV_SESSION_STARTED||!session_){
            if(session_){if(mssv_session_stop(session_.get(),100,1000)!=0)blocked_=true;session_.reset();}
            if(r.status==MSSV_SESSION_STARTED)r={MSSV_SESSION_SPAWN_FAILED,EIO,0};
            return r;
        }
        input_=FfmpegDescriptor(mssv_session_take_stdin(raw));
        output_=FfmpegDescriptor(mssv_session_take_stdout(raw));
        if(!input_||!output_){
            if(mssv_session_stop(raw,100,1000)!=0)blocked_=true;
            input_.reset();output_.reset();session_.reset();return {MSSV_SESSION_SPAWN_FAILED,EIO,0};
        }
        return r;
    }
    FfmpegDescriptor take_input()noexcept{return FfmpegDescriptor(input_.release());}
    FfmpegDescriptor take_output()noexcept{return FfmpegDescriptor(output_.release());}
    Poll poll()noexcept{
        if(!session_)return {false,false,{}};
        auto exit=mssv_session_poll_exit(session_.get());
        if(exit<0)return {false,false,{}};
        std::int64_t duration=-1;
        auto found=mssv_session_duration_ms(session_.get(),&duration);
        if(found<0||(found==1&&duration<0))return {false,exit==1,{}};
        if(found==1&&!duration_delivered_){duration_delivered_=true;return {true,exit==1,duration};}
        return {true,exit==1,{}};
    }
    std::optional<std::pair<std::int32_t,std::int32_t>> exit_result()noexcept{
        std::int32_t kind=0,value=0;
        if(!session_||mssv_session_exit_result(session_.get(),&kind,&value)!=1)return {};
        return std::pair{kind,value};
    }
    int stop(std::uint32_t grace=100,std::uint32_t kill=1000)noexcept{
        if(grace>10000||kill>10000)return EINVAL;
        std::lock_guard lock(admission_);
        if(!session_)return 0;
        const auto error=mssv_session_stop(session_.get(),grace,kill);
        if(error!=0)blocked_=true;
        input_.reset();output_.reset();
        if(error==0)session_.reset();
        return error;
    }
};
}
