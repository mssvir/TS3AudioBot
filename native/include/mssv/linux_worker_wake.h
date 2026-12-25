// Licensed under the Open Software License v. 3.0.
#ifndef MSSV_LINUX_WORKER_WAKE_H
#define MSSV_LINUX_WORKER_WAKE_H
#include <atomic>
#include <cerrno>
#include <cstdint>
#include <sys/eventfd.h>
#include <unistd.h>

namespace mssv {
// Linux eventfd completion notification. Construct before the pool;
// destroy after the pool has joined all workers. The descriptor is
// borrowed for polling only. A single consumer drains the notification
// BEFORE collecting all available pool completions. A late notification
// for an already collected completion is harmless. No completion data
// is carried by eventfd, and counts need not equal collected results.
class LinuxWorkerWake final {
public:
    LinuxWorkerWake() noexcept :fd_(::eventfd(0,EFD_NONBLOCK|EFD_CLOEXEC))
    {if(fd_<0)error_.store(errno);}
    ~LinuxWorkerWake(){if(fd_>=0)(void)::close(fd_);}
    LinuxWorkerWake(const LinuxWorkerWake&)=delete;
    LinuxWorkerWake& operator=(const LinuxWorkerWake&)=delete;
    [[nodiscard]] int fd() const noexcept {return fd_;}
    [[nodiscard]] int error() const noexcept {return error_.load();}
    static void notify(void* context) noexcept
    {if(context)static_cast<LinuxWorkerWake*>(context)->signal();}
    // A nonblocking read consumes the current coalesced count. EAGAIN
    // means there is no notification; still collect available completions.
    [[nodiscard]] bool drain() noexcept
    {
        if(fd_<0)return false;
        std::uint64_t count=0;
        for(;;){
            const auto n=::read(fd_,&count,sizeof(count));
            if(n==static_cast<ssize_t>(sizeof(count)))return true;
            if(n<0&&errno==EINTR)continue;
            if(n<0&&errno==EAGAIN)return true;
            error_.store(n<0?errno:EIO);return false;
        }
    }
private:
    void signal() noexcept
    {
        if(fd_<0)return;
        const std::uint64_t one=1;
        for(;;){
            const auto n=::write(fd_,&one,sizeof(one));
            if(n==static_cast<ssize_t>(sizeof(one)))return;
            if(n<0&&errno==EINTR)continue;
            // Saturation implies an already readable descriptor.
            if(n<0&&errno==EAGAIN)return;
            error_.store(n<0?errno:EIO);return;
        }
    }
    const int fd_;
    std::atomic<int> error_{0};
};
} // namespace mssv
#endif
