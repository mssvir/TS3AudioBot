#include "mssv/native_token_store.h"
#include <cassert>
#include <cstdlib>
#include <iostream>
#include <string>
using namespace mssv::ts;
namespace {
constexpr auto name="api-tokens.v1";
constexpr auto stage=".api-tokens.v1.next";
struct Directory {
    std::string path;int fd=-1;
    Directory(){
        const auto* tmp=std::getenv("TMPDIR");assert(tmp&&tmp[0]=='/');
        path=std::string(tmp)+"/native-token-store-XXXXXX";
        assert(mkdtemp(path.data())!=nullptr);
        fd=open(path.c_str(),O_RDONLY|O_DIRECTORY|O_CLOEXEC);assert(fd>=0);
    }
    ~Directory(){unlinkat(fd,name,0);unlinkat(fd,stage,0);close(fd);rmdir(path.c_str());}
    void put(const char* file,std::string_view value,mode_t mode=0600){
        int out=openat(fd,file,O_WRONLY|O_CREAT|O_EXCL|O_CLOEXEC,mode);assert(out>=0);
        assert(write(out,value.data(),value.size())==static_cast<ssize_t>(value.size()));
        assert(fchmod(out,mode)==0);assert(close(out)==0);
    }
};
}
int main(){
    using Store=NativeTokenStore<2>;using R=Store::Result;
    Directory dir;Store store,other;Store::Issued issued{};
    assert(!store.open_store(dir.fd));
    dir.put(name,"MSSV_API_TOKENS_V1\ntest\told\t100\n");
    assert(store.open_store(dir.fd));assert(!other.open_store(dir.fd));
    assert(store.active("test",100)=="old"&&!store.active("test",101));
    assert(store.rotate("test",200,issued)==R::committed);
    const std::string first(issued.data(),issued.size());
    assert(first.size()==64&&store.active("test",200)==first&&!store.active("test",201));
    assert(store.rotate("other",300,issued)==R::committed);
    const std::string second(issued.data(),issued.size());assert(first!=second);
    assert(store.rotate("third",500,issued)==R::rejected&&issued==Store::Issued{});
    assert(store.rotate("bad:uid",200,issued)==R::rejected);
    assert(store.rotate("test",-1,issued)==R::rejected);
    // A prior interrupted staging file cannot be silently replaced.
    dir.put(stage,"interrupted");assert(store.rotate("test",500,issued)==R::io_error);
    assert(issued==Store::Issued{}&&store.active("test",100)==first);
    assert(unlinkat(dir.fd,stage,0)==0);
    store.close_store();assert(other.open_store(dir.fd));
    assert(other.active("test",100)==first&&other.active("other",300)==second);
    assert(other.revoke("test")==R::committed&&!other.active("test",100));
    assert(other.revoke("test")==R::rejected);
    other.close_store();assert(store.open_store(dir.fd));
    assert(store.size()==1&&!store.active("test",0)&&store.active("other",300)==second);
    struct stat st{};assert(fstatat(dir.fd,name,&st,AT_SYMLINK_NOFOLLOW)==0&&(st.st_mode&0777)==0600&&st.st_nlink==1);
    // Unexpected file replacement invalidates the in-memory authority on
    // mutation; an external writer is outside the cooperative lock contract.
    assert(unlinkat(dir.fd,name,0)==0);dir.put(name,"MSSV_API_TOKENS_V1\n");
    assert(store.revoke("other")==R::unavailable&&!store.ready()&&!store.active("other",0));
    assert(store.open_store(dir.fd)&&store.size()==0);store.close_store();
    assert(fchmod(dir.fd,0755)==0&&!store.open_store(dir.fd));assert(fchmod(dir.fd,0700)==0);
    std::cout<<"NATIVE_TOKEN_STORE_PASS\n";
}
