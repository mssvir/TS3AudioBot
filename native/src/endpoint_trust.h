// Licensed under the Open Software License v. 3.0.
#ifndef MSSV_ENDPOINT_TRUST_H
#define MSSV_ENDPOINT_TRUST_H

#include "mssv/ts_identity.h"
#include <algorithm>
#include <array>
#include <cerrno>
#include <charconv>
#include <cstdint>
#include <fcntl.h>
#include <optional>
#include <string>
#include <string_view>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>

namespace mssv::ts {
inline bool decode_server_pin(std::string_view hex,PublicPoint& pin) noexcept
{
    if(hex.size()!=pin.size()*2)return false;
    for(std::size_t i=0;i<pin.size();++i){
        const auto* begin=hex.data()+i*2;
        unsigned value=0;
        const auto parsed=std::from_chars(begin,begin+2,value,16);
        if(parsed.ec!=std::errc{}||parsed.ptr!=begin+2)return false;
        pin[i]=static_cast<std::uint8_t>(value);
    }
    return pin.front()==4;
}

// Store belongs to one OS account. A lock serializes first use of the
// endpoint until encrypted session confirmation commits the candidate.
class EndpointTrust final {
public:
    EndpointTrust(const char* directory,std::string endpoint)
        :key_(with_suffix(endpoint,".pin")),staged_(with_suffix(endpoint,".pending"))
    {
        if(directory[0]!='/')return;
        directory_.value=open(directory,O_RDONLY|O_DIRECTORY|O_CLOEXEC|O_NOFOLLOW);
        if(!owned(directory_.value,S_IFDIR))return;
        const auto lockfile=with_suffix(endpoint,".lock");
        lock_.value=openat(directory_.value,lockfile.c_str(),
            O_RDWR|O_CREAT|O_CLOEXEC|O_NOFOLLOW|O_NONBLOCK,0600);
        if(!owned(lock_.value,S_IFREG)||flock(lock_.value,LOCK_EX|LOCK_NB)!=0)return;
        const Fd file{openat(directory_.value,key_.c_str(),O_RDONLY|O_CLOEXEC|O_NOFOLLOW|O_NONBLOCK)};
        if(file.value<0){
            ready_=errno==ENOENT;
            return;
        }
        struct stat info{};
        std::array<char,131> bytes{};
        const auto size=static_cast<off_t>(bytes.size());
        PublicPoint pin{};
        if(!owned(file.value,S_IFREG)||fstat(file.value,&info)!=0||info.st_size!=size||
            read(file.value,bytes.data(),bytes.size())!=size||bytes.back()!='\n'||
            !decode_server_pin({bytes.data(),bytes.size()-1},pin))return;
        saved_=pin;
        ready_=true;
        lock_.close_now();
    }

    [[nodiscard]] bool ready() const noexcept {return ready_;}
    [[nodiscard]] bool mismatch() const noexcept {return mismatch_;}

    static bool accept(void* context,const PublicPoint& point) noexcept
    {
        auto& self=*static_cast<EndpointTrust*>(context);
        if(!self.ready_)return false;
        if(self.saved_){
            self.mismatch_=*self.saved_!=point;
            return !self.mismatch_;
        }
        self.candidate_=point;
        return true;
    }

    [[nodiscard]] bool confirm() noexcept
    {
        if(saved_)return !mismatch_;
        if(!candidate_||lock_.value<0)return false;
        // A crash before publishing can leave this file. It is scoped to
        // this endpoint and removed only while holding its enrollment lock.
        if(unlinkat(directory_.value,staged_.c_str(),0)!=0&&errno!=ENOENT)return false;
        const Fd file{openat(directory_.value,staged_.c_str(),
            O_WRONLY|O_CREAT|O_EXCL|O_CLOEXEC|O_NOFOLLOW,0600)};
        if(file.value<0)return false;
        constexpr std::string_view digits="0123456789abcdef";
        std::array<char,131> bytes{};
        for(std::size_t i=0;i<candidate_->size();++i){
            const auto part=(*candidate_)[i];
            bytes[i*2]=digits[part>>4];
            bytes[i*2+1]=digits[part&15];
        }
        bytes.back()='\n';
        const bool linked=write(file.value,bytes.data(),bytes.size())==static_cast<ssize_t>(bytes.size())&&
            fsync(file.value)==0&&linkat(directory_.value,staged_.c_str(),directory_.value,key_.c_str(),0)==0;
        const bool removed=unlinkat(directory_.value,staged_.c_str(),0)==0;
        if(!linked||!removed||fsync(directory_.value)!=0)return false;
        saved_=candidate_;
        lock_.close_now();
        return true;
    }

private:
    // These are independent input ranges, not overlapping string edits.
    static std::string with_suffix(std::string_view endpoint,std::string_view suffix)
    {
        std::string result(endpoint.size()+suffix.size(),'\0');
        std::copy(endpoint.begin(),endpoint.end(),result.begin());
        std::copy(suffix.begin(),suffix.end(),result.begin()+endpoint.size());
        return result;
    }
    struct Fd {
        int value=-1;
        Fd()=default;
        explicit Fd(int fd) noexcept:value(fd){}
        Fd(const Fd&)=delete;
        Fd& operator=(const Fd&)=delete;
        ~Fd(){close_now();}
        void close_now() noexcept {if(value>=0){(void)close(value);value=-1;}}
    };

    static bool owned(int fd,mode_t type) noexcept
    {
        struct stat info{};
        return fd>=0&&fstat(fd,&info)==0&&(info.st_mode&S_IFMT)==type&&
            info.st_uid==geteuid()&&(info.st_mode&0077)==0;
    }

    std::string key_,staged_;
    Fd directory_,lock_;
    std::optional<PublicPoint> saved_,candidate_;
    bool ready_=false,mismatch_=false;
};
} // namespace mssv::ts
#endif
