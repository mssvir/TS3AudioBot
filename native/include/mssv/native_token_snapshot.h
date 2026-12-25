// Licensed under the Open Software License v. 3.0.
#pragma once
#include "mssv/native_api_auth.h"
#include "mssv/token_expiry.h"
#include <cerrno>
#include <charconv>
#include <fcntl.h>
#include <memory>
#include <new>
#include <sys/stat.h>
#include <unistd.h>

namespace mssv::ts {
// Offline migration boundary, not a LiteDB reader or authorization policy.
// Input is a trusted, owner-private, read-only regular FD containing a
// complete versioned snapshot: UID<TAB>token<TAB>UTC ticks<LF> per row.
// No plaintext logging, cache mutation, token issuance, or writes.
// Caller owns the descriptor and serializes load/lookup. Failed load
// invalidates the old snapshot so stale credentials cannot authenticate.
template<std::size_t Capacity> class NativeTokenStore;
template<std::size_t Capacity=128> class NativeTokenSnapshot final {
    friend class NativeTokenStore<Capacity>;
    static_assert(Capacity>0&&Capacity<=1024);
    static constexpr std::string_view header="MSSV_API_TOKENS_V1\n";
    static constexpr std::size_t bound=header.size()+Capacity*(128+1+256+1+19+1);
    struct Entry {
        std::array<char,128> uid{};
        std::array<char,256> token{};
        std::size_t uid_size=0,token_size=0;
        std::int64_t expiry=0;
        std::string_view user()const noexcept{return {uid.data(),uid_size};}
        std::string_view value()const noexcept{return {token.data(),token_size};}
    };
    struct Data {
        std::array<Entry,Capacity> entries{};
        std::size_t count=0;
        ~Data(){OPENSSL_cleanse(entries.data(),sizeof(entries));count=0;}
    };
    struct Buffer {
        std::array<char,bound> bytes{};
        ~Buffer(){OPENSSL_cleanse(bytes.data(),bytes.size());}
    };
public:
    NativeTokenSnapshot()=default;
    NativeTokenSnapshot(const NativeTokenSnapshot&)=delete;
    NativeTokenSnapshot& operator=(const NativeTokenSnapshot&)=delete;
    [[nodiscard]] std::size_t size()const noexcept{return data_?data_->count:0;}
    [[nodiscard]] bool ready()const noexcept{return bool(data_);}
    void clear()noexcept{data_.reset();}
    [[nodiscard]] bool load_fd(int fd) noexcept {
        clear();
        struct stat before{},after{};
        const int flags=fcntl(fd,F_GETFL);
        if(flags<0||(flags&O_ACCMODE)!=O_RDONLY||fstat(fd,&before)!=0||
            !S_ISREG(before.st_mode)||before.st_uid!=geteuid()||
            (before.st_mode&0077)||before.st_nlink!=1||
            before.st_size<static_cast<off_t>(header.size())||
            static_cast<std::uintmax_t>(before.st_size)>bound)return false;
        auto raw=std::unique_ptr<Buffer>(new(std::nothrow) Buffer{});
        auto next=std::unique_ptr<Data>(new(std::nothrow) Data{});
        if(!raw||!next)return false;
        const auto size=static_cast<std::size_t>(before.st_size);
        std::size_t offset=0;
        while(offset<size){
            const auto n=pread(fd,raw->bytes.data()+offset,size-offset,static_cast<off_t>(offset));
            if(n<0&&errno==EINTR)continue;
            if(n<=0)return false;
            offset+=static_cast<std::size_t>(n);
        }
        // Reject ordinary concurrent replacement/mutation of the source.
        // The trusted owner must still freeze writers during snapshot creation.
        if(fstat(fd,&after)!=0||before.st_dev!=after.st_dev||before.st_ino!=after.st_ino||
            before.st_size!=after.st_size||before.st_mode!=after.st_mode||
            before.st_uid!=after.st_uid||before.st_nlink!=after.st_nlink||
            before.st_mtim.tv_sec!=after.st_mtim.tv_sec||before.st_mtim.tv_nsec!=after.st_mtim.tv_nsec||
            before.st_ctim.tv_sec!=after.st_ctim.tv_sec||before.st_ctim.tv_nsec!=after.st_ctim.tv_nsec)
            return false;
        if(!parse({raw->bytes.data(),size},*next))return false;
        data_=std::move(next);return true;
    }
    [[nodiscard]] std::optional<std::string_view> active(std::string_view uid,std::int64_t now)const noexcept {
        if(!data_||!mssv::TokenExpiry::valid(now))return {};
        for(std::size_t i=0;i<data_->count;++i){
            const auto& entry=data_->entries[i];
            if(entry.user()==uid)return mssv::TokenExpiry::active(now,entry.expiry)?
                std::optional<std::string_view>{entry.value()}:std::nullopt;
        }
        return {};
    }
    struct Lookup {const NativeTokenSnapshot* snapshot;std::int64_t now;};
    static std::optional<std::string_view> lookup(void* raw,std::string_view uid)noexcept {
        if(!raw)return {};
        const auto& ctx=*static_cast<const Lookup*>(raw);
        return ctx.snapshot?ctx.snapshot->active(uid,ctx.now):std::nullopt;
    }
private:
    static bool parse(std::string_view text,Data& out)noexcept {
        if(!text.starts_with(header)||!text.ends_with('\n'))return false;
        text.remove_prefix(header.size());
        while(!text.empty()){
            if(out.count==Capacity)return false;
            const auto end=text.find('\n');
            if(end==text.npos)return false;
            const auto row=text.substr(0,end);text.remove_prefix(end+1);
            const auto a=row.find('\t');
            if(a==row.npos)return false;
            const auto b=row.find('\t',a+1);
            if(b==row.npos||row.find('\t',b+1)!=row.npos)return false;
            const auto uid=row.substr(0,a),token=row.substr(a+1,b-a-1),ticks=row.substr(b+1);
            if(!api_auth_detail::valid_credential(uid,128)||uid.find(':')!=uid.npos||
                !api_auth_detail::valid_credential(token,256)||ticks.empty()||ticks.size()>19)return false;
            for(char ch:ticks)if(ch<'0'||ch>'9')return false;
            std::int64_t expiry=0;
            const auto p=std::from_chars(ticks.data(),ticks.data()+ticks.size(),expiry);
            if(p.ec!=std::errc{}||p.ptr!=ticks.data()+ticks.size()||!mssv::TokenExpiry::valid(expiry))return false;
            for(std::size_t i=0;i<out.count;++i)
                if(out.entries[i].user()==uid||out.entries[i].value()==token)return false;
            auto& e=out.entries[out.count++];
            std::copy(uid.begin(),uid.end(),e.uid.begin());e.uid_size=uid.size();
            std::copy(token.begin(),token.end(),e.token.begin());e.token_size=token.size();e.expiry=expiry;
        }
        return true;
    }
    std::unique_ptr<Data> data_;
};
}
