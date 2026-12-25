// Licensed under OSL-3.0. Synthetic verified-image and offline token tests.
#include "mssv/native_pinned_session_library.h"
#include "mssv/native_offline_token_export.h"
#include <cassert>
#include <cstdio>
#include <vector>
using namespace mssv;
namespace {
struct Directory {
    std::string path;
    Directory(){
        const auto* tmp=std::getenv("TMPDIR");
        assert(tmp&&tmp[0]=='/');
        path=std::string(tmp)+"/native-image-reference-XXXXXX";
        assert(mkdtemp(path.data()));
    }
    ~Directory(){
        for(auto name:{"fixture.so","old.so","link.so","fixture.fifo"})
            (void)unlink((path+"/"+name).c_str());
        (void)rmdir(path.c_str());
    }
};
void write_fixture(const std::string& path,std::span<const unsigned char> data){
    int fd=open(path.c_str(),O_WRONLY|O_CREAT|O_TRUNC|O_CLOEXEC|O_NOFOLLOW,0600);
    assert(fd>=0&&fchmod(fd,0600)==0);
    if(!data.empty())assert(write(fd,data.data(),data.size())==static_cast<ssize_t>(data.size()));
    assert(close(fd)==0);
}
std::string digest(std::span<const unsigned char> bytes){
    std::array<unsigned char,32> hash{};unsigned len=0;
    assert(EVP_Digest(bytes.data(),bytes.size(),hash.data(),&len,EVP_sha256(),nullptr)==1&&len==hash.size());
    std::string out;
    for(auto byte:hash){out+="0123456789abcdef"[byte>>4];out+="0123456789abcdef"[byte&15];}
    return out;
}
void pinned_image(){
    Directory dir;
    auto path=dir.path+"/fixture.so",old=dir.path+"/old.so",link=dir.path+"/link.so",fifo=dir.path+"/fixture.fifo";
    const std::array<unsigned char,5> payload{1,2,3,4,5};
    const std::array<unsigned char,3> replacement{9,9,9};
    write_fixture(path,payload);
    auto hash=digest(payload);
    auto image=NativeVerifiedSessionImage::open(path,hash,false);
    assert(image&&lseek(image->fd(),0,SEEK_CUR)==0);
    std::array<unsigned char,5> readback{};
    assert(read(image->fd(),readback.data(),readback.size())==5&&readback==payload);
    assert(lseek(image->fd(),0,SEEK_SET)==0&&rename(path.c_str(),old.c_str())==0);
    write_fixture(path,replacement);
    assert(read(image->fd(),readback.data(),readback.size())==5&&readback==payload);
    assert(!NativeVerifiedSessionImage::open(path,hash,false));
    write_fixture(path,payload);
    assert(!NativeVerifiedSessionImage::open(path,std::string(64,'0'),false));
    for(auto invalid:{"","fixture.so","/tmp/../fixture.so"})
        assert(!NativeVerifiedSessionImage::open(invalid,hash,false));
    for(const auto& invalid:{std::string{},std::string("abcd"),std::string(64,'z')})
        assert(!NativeVerifiedSessionImage::open(path,invalid,false));
    assert(symlink(path.c_str(),link.c_str())==0);
    assert(!NativeVerifiedSessionImage::open(link,hash,false));
    for(auto mode:{0620,0602}){
        assert(chmod(path.c_str(),mode)==0);
        assert(!NativeVerifiedSessionImage::open(path,hash,false));
    }
    assert(chmod(path.c_str(),0600)==0);
    assert(!NativeVerifiedSessionImage::open(dir.path,hash,false));
    write_fixture(path,{});
    assert(!NativeVerifiedSessionImage::open(path,hash,false));
    assert(truncate(path.c_str(),64LL*1024*1024+1)==0);
    assert(!NativeVerifiedSessionImage::open(path,hash,false));
    assert(mkfifo(fifo.c_str(),0600)==0);
    assert(!NativeVerifiedSessionImage::open(fifo,hash,false));
}
void offline_tokens(){
    using E=NativeOfflineTokenExport;
    const std::array<NativeOfflineTokenRow,2> rows{{{"رادیو","token-a",0},{"test","token-b",3155378975999999999LL}}};
    auto exported=E::from_rows(rows,true);
    assert(exported&&exported->count()==2&&exported->bytes()==
        "MSSV_API_TOKENS_V1\ntest\ttoken-b\t3155378975999999999\nرادیو\ttoken-a\t0\n");
    assert(!E::from_rows(rows,false));
    const std::array<NativeOfflineTokenRow,3> ordered{{{"permanent","p",3155378975999999999LL},{"finite","f",200},{"expired","e",100}}};
    auto exact=E::from_rows(ordered,true);
    assert(exact&&exact->count()==3&&exact->bytes()==
        "MSSV_API_TOKENS_V1\nexpired\te\t100\nfinite\tf\t200\npermanent\tp\t3155378975999999999\n");
    auto invalid=rows;invalid[1].uid="invalid:uid";assert(!E::from_rows(invalid,true));
    invalid=rows;invalid[1].token=invalid[0].token;assert(!E::from_rows(invalid,true));
    invalid=rows;invalid[1].uid=invalid[0].uid;assert(!E::from_rows(invalid,true));
    invalid=rows;invalid[1].utc_ticks=-1;assert(!E::from_rows(invalid,true));
    std::vector<NativeOfflineTokenRow> overflow(E::capacity+1,rows[0]);assert(!E::from_rows(overflow,true));
}
}
int main(){pinned_image();offline_tokens();}
