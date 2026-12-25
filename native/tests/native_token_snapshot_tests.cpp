#include "mssv/native_token_snapshot.h"
#include <cassert>
#include <cstdlib>
#include <iostream>
#include <string>
using namespace mssv::ts;
namespace {
struct Fixture {
    std::string path;
    int fd=-1;
    explicit Fixture(std::string_view contents,mode_t mode=0600,bool writable=false){
        const auto* tmp=std::getenv("TMPDIR");
        assert(tmp&&tmp[0]=='/');
        path=std::string(tmp)+"/mssv-token-snapshot-XXXXXX";
        auto out=mkstemp(path.data());assert(out>=0);
        std::size_t offset=0;
        while(offset<contents.size()){
            auto n=write(out,contents.data()+offset,contents.size()-offset);
            if(n<0&&errno==EINTR)continue;
            assert(n>0);offset+=static_cast<std::size_t>(n);
        }
        assert(fchmod(out,mode)==0);assert(close(out)==0);
        fd=open(path.data(),(writable?O_RDWR:O_RDONLY)|O_CLOEXEC|O_NOFOLLOW);assert(fd>=0);
    }
    ~Fixture(){if(fd>=0)close(fd);unlink(path.data());}
    Fixture(const Fixture&)=delete;
};
using Snapshot=NativeTokenSnapshot<2>;
constexpr std::string_view header="MSSV_API_TOKENS_V1\n";
}
int main(){
    Snapshot s;
    const auto valid=std::string(header)+"test\ttoken\t100\nother\tsecond\t3155378975999999999\n";
    Fixture f(valid);assert(lseek(f.fd,2,SEEK_SET)==2);assert(s.load_fd(f.fd));assert(lseek(f.fd,0,SEEK_CUR)==2);
    assert(s.ready()&&s.size()==2);
    Snapshot::Lookup ctx{&s,100};
    const auto auth=[&](std::string_view h){return authenticate_native_api(h,false,Snapshot::lookup,&ctx).status;};
    assert(auth("Basic dGVzdDp0b2tlbg==")==ApiAuthStatus::authenticated);
    ctx.now=101;assert(auth("Basic dGVzdDp0b2tlbg==")==ApiAuthStatus::denied);
    assert(auth("Basic b3RoZXI6c2Vjb25k")==ApiAuthStatus::authenticated);
    ctx.now=mssv::TokenExpiry::max_tick;assert(auth("Basic b3RoZXI6c2Vjb25k")==ApiAuthStatus::authenticated);
    ctx.now=-1;assert(auth("Basic b3RoZXI6c2Vjb25k")==ApiAuthStatus::denied);
    const std::array<std::string_view,7> bad={
        "test\ttoken\t100\ntest\tsecond\t200\n",
        "test\ttoken\t100\nother\ttoken\t200\n",
        "test\ttoken\t3155378976000000000\n",
        "test\ttoken\t-1\n",
        "test\ttoken\t100",
        "test\ttoken\t100\nother\tsecond\t100\nthird\tthird\t100\n",
        "bad:uid\ttoken\t100\n"
    };
    for(auto invalid:bad){
        assert(s.load_fd(f.fd));
        Fixture reject(std::string(header)+std::string(invalid));
        assert(!s.load_fd(reject.fd)&&!s.ready()&&s.size()==0);
        ctx.now=100;assert(auth("Basic dGVzdDp0b2tlbg==")==ApiAuthStatus::denied);
    }
    Fixture world(valid,0644);assert(!s.load_fd(world.fd));
    Fixture writable(valid,0600,true);assert(!s.load_fd(writable.fd));
    Fixture empty(header);assert(s.load_fd(empty.fd)&&s.ready()&&s.size()==0);
    assert(!s.active("test",100));
    std::cout<<"NATIVE_TOKEN_SNAPSHOT_PASS\n";
}
