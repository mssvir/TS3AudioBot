// Test-only subprocess adapter. Never install or ship with the service.
// Only synthetic credentials are returned over the fixture's captured pipe.
#include "mssv/native_token_store.h"
#include <string_view>
int main(int argc,char** argv){
    using Store=mssv::ts::NativeTokenStore<>;
    if(argc!=3)return 2;
    int fd=-1;std::string_view arg(argv[1]);
    const auto parsed=std::from_chars(arg.data(),arg.data()+arg.size(),fd);
    if(parsed.ec!=std::errc{}||parsed.ptr!=arg.data()+arg.size()||fd<3)return 2;
    Store store;
    if(!store.open_store(fd))return 3;
    if(std::string_view(argv[2])=="revoke")
        return store.revoke("test")==Store::Result::committed?0:4;
    if(std::string_view(argv[2])!="rotate")return 2;
    Store::Issued issued{};
    if(store.rotate("test",mssv::TokenExpiry::max_tick,issued)!=Store::Result::committed)return 4;
    std::size_t done=0;
    while(done<issued.size()){
        const auto n=write(STDOUT_FILENO,issued.data()+done,issued.size()-done);
        if(n<0&&errno==EINTR)continue;
        if(n<=0)break;
        done+=static_cast<std::size_t>(n);
    }
    OPENSSL_cleanse(issued.data(),issued.size());
    return done==issued.size()?0:5;
}
