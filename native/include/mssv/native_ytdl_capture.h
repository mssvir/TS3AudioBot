// Licensed under OSL-3.0. Linux quiet, bounded process-session capture.
// Run only on an existing bounded worker, never the daemon poll thread.
#pragma once
#include "mssv/native_ytdl_backend.h"
#include "mssv/native_ytdl_sandbox_policy.h"
#include "mssv/native_ffmpeg_process.h"
#include <array>
#include <atomic>
#include <fcntl.h>
#include <poll.h>
#include <sys/stat.h>

namespace mssv {
class NativeYtdlProcessCapture final {
public:
    using Clock=std::chrono::steady_clock;
    using S=NativeYtdlStatus;
    // Trusted application attestation of executable, immutable directory,
    // dependencies, descendant egress and OS sandbox policy.
    // The callback alone is NOT an OS sandbox; no default permit.
    using Permit=std::function<bool(const NativeYtdlInvocation&)>;
    explicit NativeYtdlProcessCapture(Permit permit,bool sandbox_status=false):permit_(std::move(permit)),sandbox_status_(sandbox_status){}
    [[nodiscard]] NativeYtdlCapture operator()(const NativeYtdlInvocation& invocation,
        std::stop_token stop,Clock::time_point deadline)const{
        if(stop.stop_requested())return {S::cancelled};
        const auto limit=std::min(deadline,Clock::now()+std::chrono::seconds{20});
        if(Clock::now()>=limit)return {S::timeout};
        if(cleanup_failed_.load(std::memory_order_acquire))return {S::cleanup_failed};
        if(!permit_||!audio::ffmpeg_valid_argv(invocation.executable,invocation.arguments)||
            !permit_(invocation))return {S::denied};
        struct stat st{};
        // Final symlink and mutable file rejection. Immutable parent path,
        // dependencies/interpreter and egress remain launcher obligations.
        if(lstat(invocation.executable.c_str(),&st)!=0||!S_ISREG(st.st_mode)||
            (st.st_uid!=0&&st.st_uid!=geteuid())||(st.st_mode&(S_IWGRP|S_IWOTH))||
            access(invocation.executable.c_str(),X_OK)!=0)return {S::unavailable};
        if(stop.stop_requested())return {S::cancelled};
        if(Clock::now()>=limit)return {S::timeout};
        std::array<const char*,256> argv{};
        for(std::size_t i=0;i<invocation.arguments.size();++i)argv[i]=invocation.arguments[i].c_str();
        mssv_process_session* raw=nullptr;std::int32_t err=0;std::uint32_t retry=0;
        const auto status=mssv_session_open_quiet_restricted(invocation.executable.c_str(),argv.data(),
            static_cast<std::uint32_t>(invocation.arguments.size()),&raw,&err,&retry);
        std::unique_ptr<mssv_process_session,decltype(&mssv_session_destroy)> session(raw,&mssv_session_destroy);
        if(status!=MSSV_SESSION_STARTED||!session){
            if(status==MSSV_SESSION_INVALID_ARGUMENT)return {S::denied};
            if(status==MSSV_SESSION_SPAWN_FAILED)return {S::failed};
            return {S::unavailable};
        }
        audio::FfmpegDescriptor output(mssv_session_take_stdout(raw));
        const auto fail=[&](S reason)->NativeYtdlCapture{
            output.reset();
            if(mssv_session_stop(raw,100,1000)==0)return {reason};
            cleanup_failed_.store(true,std::memory_order_release);
            return {S::cleanup_failed};
        };
        if(!output)return fail(S::failed);
        const int flags=fcntl(output.get(),F_GETFL);
        if(flags<0||fcntl(output.get(),F_SETFL,flags|O_NONBLOCK)<0)return fail(S::failed);
        std::string bytes;
        std::array<char,8192> buffer{};
        bool eof=false,exited=false;
        for(;;){
            if(stop.stop_requested())return fail(S::cancelled);
            if(Clock::now()>=limit)return fail(S::timeout);
            if(!eof){
                const auto n=read(output.get(),buffer.data(),buffer.size());
                if(n>0){
                    if(static_cast<std::size_t>(n)>native_ytdl_output_limit-bytes.size())return fail(S::overflow);
                    try{bytes.append(buffer.data(),static_cast<std::size_t>(n));}
                    catch(...){return fail(S::failed);}
                    continue;
                }
                if(n==0){eof=true;output.reset();}
                else if(errno!=EAGAIN&&errno!=EWOULDBLOCK&&errno!=EINTR)return fail(S::failed);
            }
            if(!exited){
                const auto done=mssv_session_poll_exit(raw);
                if(done<0)return fail(S::failed);
                exited=done==1;
            }
            if(eof&&exited)break;
            pollfd descriptor{eof?-1:output.get(),POLLIN,0};
            const auto remain=std::chrono::ceil<std::chrono::milliseconds>(limit-Clock::now()).count();
            const auto wait=static_cast<int>(std::clamp<std::int64_t>(remain,0,20));
            const auto ready=poll(&descriptor,1,wait);
            if(ready<0&&errno!=EINTR)return fail(S::failed);
            if(descriptor.revents&(POLLNVAL|POLLERR))return fail(S::failed);
        }
        if(stop.stop_requested())return fail(S::cancelled);
        if(Clock::now()>=limit)return fail(S::timeout);
        std::int32_t kind=0,value=0;
        if(mssv_session_exit_result(raw,&kind,&value)!=1||kind!=MSSV_SESSION_EXIT_CODE)
            return fail(S::failed);
        if(value!=0){
            if(sandbox_status_){
                if(value==ytdl_sandbox_unavailable)return fail(S::unavailable);
                if(value==ytdl_sandbox_denied)return fail(S::denied);
                if(value==ytdl_sandbox_timeout)return fail(S::timeout);
                if(value==ytdl_sandbox_credentials||value==ytdl_provider_authentication)return fail(S::authentication_required);
                if(value==ytdl_provider_timeout)return fail(S::provider_timeout);
                if(value==ytdl_provider_not_found)return fail(S::not_found);
                if(value==ytdl_provider_no_format)return fail(S::no_playable_format);
                if(value==ytdl_provider_network)return fail(S::network_error);
            }
            return fail(S::failed);
        }
        return {S::ok,std::move(bytes)};
    }
private:
    const Permit permit_;
    const bool sandbox_status_;
    // A failed cleanup fences new yt-dlp launches service-wide. The shared
    // session quota also retains unconfirmed process reservations.
    inline static std::atomic_bool cleanup_failed_{false};
};
}
