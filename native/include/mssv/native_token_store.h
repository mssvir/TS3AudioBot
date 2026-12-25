// Licensed under the Open Software License v. 3.0.
#pragma once
#include "mssv/native_token_snapshot.h"
#include <openssl/rand.h>
#include <sys/file.h>
#include <cstdio>

namespace mssv::ts {
// Linux native persistence for one already-imported, private snapshot.
// The caller serializes access and owns the explicit migration/rights policy.
// A dedicated 0700 directory is required. All cooperative writers acquire
// the same directory flock. No automatic creation, fallback, or repair.
// The service must not share this directory with a legacy DB writer.
template<std::size_t Capacity=128> class NativeTokenStore final {
    using Snapshot=NativeTokenSnapshot<Capacity>;
    using Data=typename Snapshot::Data;
    using Buffer=typename Snapshot::Buffer;
    static constexpr auto filename="api-tokens.v1";
    static constexpr auto staging=".api-tokens.v1.next";
    struct Fd {
        int value=-1;
        ~Fd(){reset();}
        void reset()noexcept{if(value>=0)(void)close(value);value=-1;}
        Fd()=default;
        explicit Fd(int fd):value(fd){}
        Fd(const Fd&)=delete;
        Fd& operator=(const Fd&)=delete;
    };
    struct Secret {
        std::array<unsigned char,32> bytes{};
        ~Secret(){OPENSSL_cleanse(bytes.data(),bytes.size());}
    };
public:
    enum class Result { committed, rejected, io_error, unavailable, uncertain };
    using Issued=std::array<char,64>;
    NativeTokenStore()=default;
    NativeTokenStore(const NativeTokenStore&)=delete;
    NativeTokenStore& operator=(const NativeTokenStore&)=delete;
    [[nodiscard]] bool ready()const noexcept{return directory_.value>=0&&snapshot_.ready();}
    [[nodiscard]] std::size_t size()const noexcept{return snapshot_.size();}
    void close_store()noexcept{snapshot_.clear();directory_.reset();}
    [[nodiscard]] bool open_store(int dirfd)noexcept {
        close_store();
        // Open a new file description: duplicating the caller's descriptor
        // would share its flock and could admit two store owners.
        directory_.value=openat(dirfd,".",O_RDONLY|O_DIRECTORY|O_CLOEXEC|O_NOFOLLOW);
        struct stat dir{};
        if(directory_.value<0||fstat(directory_.value,&dir)!=0||!S_ISDIR(dir.st_mode)||
            dir.st_uid!=geteuid()||(dir.st_mode&0777)!=0700||
            flock(directory_.value,LOCK_EX|LOCK_NB)!=0){close_store();return false;}
        Fd file(openat(directory_.value,filename,O_RDONLY|O_CLOEXEC|O_NOFOLLOW|O_NONBLOCK));
        if(file.value<0||fstat(file.value,&published_)!=0||
            !snapshot_.load_fd(file.value)||!unchanged()){close_store();return false;}
        return true;
    }
    // Return a borrowed credential valid only until the next mutation.
    [[nodiscard]] std::optional<std::string_view> active(std::string_view uid,std::int64_t now)const noexcept {
        // Refuse stale authentication after unexpected external replacement.
        return ready()&&unchanged()?snapshot_.active(uid,now):std::nullopt;
    }
    [[nodiscard]] Result rotate(std::string_view uid,std::int64_t expiry,Issued& issued)noexcept {
        OPENSSL_cleanse(issued.data(),issued.size());
        if(!ready())return Result::unavailable;
        if(!api_auth_detail::valid_credential(uid,128)||uid.find(':')!=uid.npos||
            !mssv::TokenExpiry::valid(expiry))return Result::rejected;
        auto next=copy_data();if(!next)return Result::io_error;
        auto index=find(*next,uid);
        if(!index){
            if(next->count==Capacity)return Result::rejected;
            index=next->count++;
        }
        Secret random;
        Issued candidate{};
        struct Wipe {Issued& data;~Wipe(){OPENSSL_cleanse(data.data(),data.size());}} wipe{candidate};
        if(RAND_bytes(random.bytes.data(),static_cast<int>(random.bytes.size()))!=1)return Result::io_error;
        constexpr std::string_view hex="0123456789abcdef";
        for(std::size_t i=0;i<random.bytes.size();++i){
            candidate[2*i]=hex[random.bytes[i]>>4];candidate[2*i+1]=hex[random.bytes[i]&15];
        }
        const std::string_view token(candidate.data(),candidate.size());
        for(std::size_t i=0;i<next->count;++i)
            if(next->entries[i].value()==token)return Result::rejected;
        auto& e=next->entries[*index];
        // UID may be a borrowed view into the old snapshot, which remains
        // alive until persistence completes.
        OPENSSL_cleanse(&e,sizeof(e));e.uid_size=uid.size();e.token_size=token.size();e.expiry=expiry;
        std::copy(uid.begin(),uid.end(),e.uid.begin());
        std::copy(token.begin(),token.end(),e.token.begin());
        const auto result=publish(std::move(next));
        if(result==Result::committed)issued=candidate;
        return result;
    }
    [[nodiscard]] Result revoke(std::string_view uid)noexcept {
        if(!ready())return Result::unavailable;
        auto next=copy_data();if(!next)return Result::io_error;
        const auto index=find(*next,uid);if(!index)return Result::rejected;
        for(std::size_t i=*index;i+1<next->count;++i)next->entries[i]=next->entries[i+1];
        --next->count;OPENSSL_cleanse(&next->entries[next->count],sizeof(next->entries[0]));
        return publish(std::move(next));
    }
private:
    std::unique_ptr<Data> copy_data()const noexcept {
        return std::unique_ptr<Data>(new(std::nothrow) Data(*snapshot_.data_));
    }
    static std::optional<std::size_t> find(const Data& data,std::string_view uid)noexcept {
        for(std::size_t i=0;i<data.count;++i)if(data.entries[i].user()==uid)return i;
        return {};
    }
    static bool same(const struct stat& a,const struct stat& b)noexcept {
        return a.st_dev==b.st_dev&&a.st_ino==b.st_ino&&a.st_size==b.st_size&&
            a.st_mode==b.st_mode&&a.st_uid==b.st_uid&&a.st_nlink==b.st_nlink&&
            a.st_mtim.tv_sec==b.st_mtim.tv_sec&&a.st_mtim.tv_nsec==b.st_mtim.tv_nsec&&
            a.st_ctim.tv_sec==b.st_ctim.tv_sec&&a.st_ctim.tv_nsec==b.st_ctim.tv_nsec;
    }
    bool unchanged()const noexcept {
        struct stat current{},dir{};
        return fstat(directory_.value,&dir)==0&&dir.st_uid==geteuid()&&(dir.st_mode&0777)==0700&&
            fstatat(directory_.value,filename,&current,AT_SYMLINK_NOFOLLOW)==0&&same(published_,current);
    }
    static bool sync_fd(int fd)noexcept {
        int r;do{r=fsync(fd);}while(r<0&&errno==EINTR);return r==0;
    }
    static bool write_all(int fd,const char* data,std::size_t n)noexcept {
        while(n){const auto w=write(fd,data,n);if(w<0&&errno==EINTR)continue;
            if(w<=0)return false;
            data+=w;n-=static_cast<std::size_t>(w);}
        return true;
    }
    static std::optional<std::size_t> serialize(const Data& data,Buffer& buffer)noexcept {
        auto* out=buffer.bytes.data();auto* end=out+buffer.bytes.size();
        const auto append=[&](std::string_view value){
            if(static_cast<std::size_t>(end-out)<value.size())return false;
            out=std::copy(value.begin(),value.end(),out);return true;
        };
        if(!append(Snapshot::header))return {};
        for(std::size_t i=0;i<data.count;++i){
            const auto& e=data.entries[i];char ticks[20];
            const auto converted=std::to_chars(ticks,ticks+sizeof(ticks),e.expiry);
            if(converted.ec!=std::errc{}||!append(e.user())||!append("\t")||!append(e.value())||
                !append("\t")||!append({ticks,static_cast<std::size_t>(converted.ptr-ticks)})||!append("\n"))return {};
        }
        return static_cast<std::size_t>(out-buffer.bytes.data());
    }
    Result publish(std::unique_ptr<Data> next)noexcept {
        if(!unchanged()){close_store();return Result::unavailable;}
        auto raw=std::unique_ptr<Buffer>(new(std::nothrow) Buffer{});
        if(!raw)return Result::io_error;
        const auto n=serialize(*next,*raw);if(!n)return Result::rejected;
        // Never overwrite an abandoned staging entry; recovery must be
        // explicit. Cleanup only the staging file created by this call.
        Fd temp(openat(directory_.value,staging,O_WRONLY|O_CREAT|O_EXCL|O_CLOEXEC|O_NOFOLLOW,0600));
        if(temp.value<0)return Result::io_error;
        const auto cleanup=[&](){(void)unlinkat(directory_.value,staging,0);};
        if(fchmod(temp.value,0600)!=0||!write_all(temp.value,raw->bytes.data(),*n)||!sync_fd(temp.value)){
            cleanup();return Result::io_error;
        }
        if(!unchanged()){cleanup();close_store();return Result::unavailable;}
        if(renameat(directory_.value,staging,directory_.value,filename)!=0){cleanup();return Result::io_error;}
        // After rename, a failed directory sync is ambiguous across crash.
        // Never report success, return a token, or continue with stale cache.
        if(!sync_fd(directory_.value)||fstat(temp.value,&published_)!=0||!unchanged()){
            close_store();return Result::uncertain;
        }
        snapshot_.data_=std::move(next);
        return Result::committed;
    }
    Fd directory_;
    Snapshot snapshot_;
    struct stat published_{};
};
}
