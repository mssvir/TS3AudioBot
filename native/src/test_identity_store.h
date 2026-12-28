// Licensed under the Open Software License v. 3.0.
#ifndef MSSV_TEST_IDENTITY_STORE_H
#define MSSV_TEST_IDENTITY_STORE_H

#include "mssv/ts_identity.h"
#include <openssl/crypto.h>
#include <array>
#include <cerrno>
#include <cstdio>
#include <fcntl.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>

namespace mssv::ts {
enum class TestIdentityStatus { unavailable, loaded, created };

namespace test_identity_detail {
struct File final {
    explicit File(int fd) noexcept:value(fd){}
    File(const File&)=delete;
    File& operator=(const File&)=delete;
    ~File(){if(value>=0)(void)close(value);}
    int value;
};

inline bool private_stat(int fd,mode_t type,struct stat& info) noexcept
{
    return fd>=0&&fstat(fd,&info)==0&&(info.st_mode&S_IFMT)==type&&
        info.st_uid==geteuid()&&(info.st_mode&0077)==0;
}

struct KeyText final {
    // Official key encoding (up to 225 chars) plus LF.
    std::array<char,226> bytes{};
    ~KeyText(){OPENSSL_cleanse(bytes.data(),bytes.size());}
};

inline bool read_key(int fd,std::span<char> bytes) noexcept
{
    while(!bytes.empty()){
        const auto count=read(fd,bytes.data(),bytes.size());
        if(count<0&&errno==EINTR)continue;
        if(count<=0)return false;
        bytes=bytes.subspan(static_cast<std::size_t>(count));
    }
    return true;
}

inline bool write_key(int fd,std::span<const char> bytes) noexcept
{
    while(!bytes.empty()){
        const auto count=write(fd,bytes.data(),bytes.size());
        if(count<0&&errno==EINTR)continue;
        if(count<=0)return false;
        bytes=bytes.subspan(static_cast<std::size_t>(count));
    }
    return true;
}
} // namespace test_identity_detail

// Each bot owns one Official TeamSpeak identity file within an existing
// private directory. Ordinary runs never export or replace a stored key.
inline TestIdentityStatus open_test_identity(const char* root,std::string_view bot_id,
    Identity& identity,IdentityOffsets& offsets,bool create=true) noexcept
{
    using namespace test_identity_detail;
    constexpr std::size_t max_id=32;
    if(root[0]!='/'||bot_id.empty()||bot_id.size()>max_id)
        return TestIdentityStatus::unavailable;
    for(const char c:bot_id){
        if(!((c>='a'&&c<='z')||(c>='0'&&c<='9')||c=='-'||c=='_'))
            return TestIdentityStatus::unavailable;
    }
    const File dir(open(root,O_RDONLY|O_DIRECTORY|O_CLOEXEC|O_NOFOLLOW));
    struct stat info{};
    if(!private_stat(dir.value,S_IFDIR,info))return TestIdentityStatus::unavailable;

    std::array<char,max_id+sizeof(".identity")> name{};
    std::array<char,max_id+sizeof(".pending")> staged{};
    std::array<char,max_id+sizeof(".lock")> lock_name{};
    const auto length=static_cast<int>(bot_id.size());
    std::snprintf(name.data(),name.size(),"%.*s.identity",length,bot_id.data());
    std::snprintf(staged.data(),staged.size(),"%.*s.pending",length,bot_id.data());
    std::snprintf(lock_name.data(),lock_name.size(),"%.*s.lock",length,bot_id.data());

    const File lock(openat(dir.value,lock_name.data(),O_RDWR|O_CREAT|O_CLOEXEC|O_NOFOLLOW|O_NONBLOCK,0600));
    if(!private_stat(lock.value,S_IFREG,info)||info.st_nlink!=1||flock(lock.value,LOCK_EX)!=0)
        return TestIdentityStatus::unavailable;
    // Recover a stale staging link only while holding this bot's lock.
    if(unlinkat(dir.value,staged.data(),0)!=0&&errno!=ENOENT)
        return TestIdentityStatus::unavailable;

    KeyText text;
    const File existing(openat(dir.value,name.data(),O_RDONLY|O_CLOEXEC|O_NOFOLLOW|O_NONBLOCK));
    if(existing.value>=0){
        if(!private_stat(existing.value,S_IFREG,info)||info.st_nlink!=1||info.st_size<=1||
            info.st_size>static_cast<off_t>(text.bytes.size()))
            return TestIdentityStatus::unavailable;
        auto bytes=std::span{text.bytes}.first(static_cast<std::size_t>(info.st_size));
        if(!read_key(existing.value,bytes)||bytes.back()!='\n')return TestIdentityStatus::unavailable;
        const std::string_view encoded{bytes.data(),bytes.size()-1};
        if(encoded.find('V')==std::string_view::npos||!identity.import_identity_string(encoded,offsets))
            return TestIdentityStatus::unavailable;
        return TestIdentityStatus::loaded;
    }
    if(errno!=ENOENT||!create||!identity.generate_with_default_security(offsets))
        return TestIdentityStatus::unavailable;
    const auto count=identity.official_identity(offsets.valid,std::span{text.bytes}.first(text.bytes.size()-1));
    if(!count)return TestIdentityStatus::unavailable;
    text.bytes[*count]='\n';

    const File pending(openat(dir.value,staged.data(),O_WRONLY|O_CREAT|O_EXCL|O_CLOEXEC|O_NOFOLLOW,0600));
    if(pending.value<0)return TestIdentityStatus::unavailable;
    const bool published=write_key(pending.value,std::span{text.bytes}.first(*count+1))&&
        fsync(pending.value)==0&&linkat(dir.value,staged.data(),dir.value,name.data(),0)==0;
    const bool removed=unlinkat(dir.value,staged.data(),0)==0;
    if(!published||!removed||fsync(dir.value)!=0)return TestIdentityStatus::unavailable;
    return TestIdentityStatus::created;
}
} // namespace mssv::ts
#endif
