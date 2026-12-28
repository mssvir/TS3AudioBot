// TS3AudioBot contributors. Licensed under OSL-3.0.
// Native configuration persistence and bot-profile layout migration.
#pragma once
#include "mssv/native_config_schema.h"
#include "mssv/native_toml.h"
#include <array>
#include <cerrno>
#include <cstring>
#include <cstdio>
#include <dirent.h>
#include <fcntl.h>
#include <functional>
#include <memory>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <unistd.h>
namespace mssv {
enum class NativeConfigIo {ok,missing,exists,invalid,io_error,uncertain};
namespace native_config_io_detail {
struct Fd {
    int value=-1;
    explicit Fd(int fd=-1):value(fd){}
    ~Fd(){if(value>=0)(void)::close(value);}
    Fd(const Fd&)=delete;Fd& operator=(const Fd&)=delete;
    Fd(Fd&& other)noexcept:value(std::exchange(other.value,-1)){}
    explicit operator bool()const noexcept{return value>=0;}
};
inline constexpr std::size_t limit=8*1024*1024;
inline bool name_ok(std::string_view s)noexcept{
    if(s.empty()||s.size()>64)return false;
    for(char c:s)if(!((c>='a'&&c<='z')||(c>='A'&&c<='Z')||(c>='0'&&c<='9')||c=='-'||c=='_'))return false;
    return true;
}
inline bool component(std::string_view s)noexcept{
    return !s.empty()&&s.size()<=255&&s!="."&&s!=".."&&s.find('/')==s.npos&&s.find('\0')==s.npos;
}
inline bool safe_dir(int fd)noexcept{
    struct stat s{};return fd>=0&&fstat(fd,&s)==0&&S_ISDIR(s.st_mode)&&s.st_uid==geteuid()&&!(s.st_mode&0022);
}
inline bool safe_file(const struct stat& s)noexcept{
    return S_ISREG(s.st_mode)&&s.st_uid==geteuid()&&!(s.st_mode&0022)&&s.st_nlink==1&&s.st_size>=0&&
        static_cast<std::uintmax_t>(s.st_size)<=limit;
}
inline bool same(const struct stat& a,const struct stat& b)noexcept{
    return a.st_dev==b.st_dev&&a.st_ino==b.st_ino&&a.st_size==b.st_size&&a.st_mode==b.st_mode&&a.st_uid==b.st_uid&&
        a.st_nlink==b.st_nlink&&a.st_mtim.tv_sec==b.st_mtim.tv_sec&&a.st_mtim.tv_nsec==b.st_mtim.tv_nsec&&
        a.st_ctim.tv_sec==b.st_ctim.tv_sec&&a.st_ctim.tv_nsec==b.st_ctim.tv_nsec;
}
inline Fd open_dir(int parent,const char* name,bool create=false)noexcept{
    if(!safe_dir(parent))return Fd{};
    if(create&&mkdirat(parent,name,0700)!=0&&errno!=EEXIST)return Fd{};
    Fd fd(openat(parent,name,O_RDONLY|O_DIRECTORY|O_CLOEXEC|O_NOFOLLOW));
    if(!safe_dir(fd.value))return Fd{};
    return fd;
}
inline NativeConfigIo read_file(int parent,const char* name,std::string& output){
    output.clear();if(!safe_dir(parent))return NativeConfigIo::invalid;
    Fd fd(openat(parent,name,O_RDONLY|O_CLOEXEC|O_NOFOLLOW|O_NONBLOCK));
    if(!fd)return errno==ENOENT?NativeConfigIo::missing:NativeConfigIo::io_error;
    struct stat a{},b{};
    if(fstat(fd.value,&a)!=0||!safe_file(a))return NativeConfigIo::invalid;
    std::string staged(static_cast<std::size_t>(a.st_size),'\0');std::size_t offset=0;
    while(offset<staged.size()){
        auto n=pread(fd.value,staged.data()+offset,staged.size()-offset,static_cast<off_t>(offset));
        if(n<0&&errno==EINTR)continue;
        if(n<=0)return NativeConfigIo::io_error;
        offset+=static_cast<std::size_t>(n);
    }
    if(fstat(fd.value,&b)!=0||!same(a,b))return NativeConfigIo::io_error;
    output=std::move(staged);return NativeConfigIo::ok;
}
inline bool sync(int fd)noexcept{int r;do{r=fsync(fd);}while(r<0&&errno==EINTR);return r==0;}
inline int rename_new(int source,const char* old,int target,const char* name)noexcept{
    return static_cast<int>(syscall(SYS_renameat2,source,old,target,name,1u)); // RENAME_NOREPLACE
}
// Serialized owner only. Never reuse an abandoned staging file.
using PublishCheck=std::function<bool()>;
inline NativeConfigIo write_file(int parent,const char* name,std::string_view bytes,bool replace,
    const PublishCheck& publish={}){
    if(!safe_dir(parent)||bytes.size()>limit)return NativeConfigIo::invalid;
    struct stat before{};
    if(fstatat(parent,name,&before,AT_SYMLINK_NOFOLLOW)==0){
        if(!replace)return NativeConfigIo::exists;
        if(!safe_file(before))return NativeConfigIo::invalid;
    }else if(errno!=ENOENT)return NativeConfigIo::io_error;
    else if(replace)return NativeConfigIo::missing;
    std::string temp="."+std::string(name)+".native-next";
    Fd fd(openat(parent,temp.c_str(),O_WRONLY|O_CREAT|O_EXCL|O_CLOEXEC|O_NOFOLLOW,0600));
    if(!fd)return NativeConfigIo::io_error;
    struct Cleanup{int parent;const char* name;bool active=true;~Cleanup(){if(active)(void)unlinkat(parent,name,0);}} cleanup{parent,temp.c_str()};
    if(fchmod(fd.value,0600)!=0)return NativeConfigIo::io_error;
    std::size_t offset=0;
    while(offset<bytes.size()){
        auto n=write(fd.value,bytes.data()+offset,bytes.size()-offset);
        if(n<0&&errno==EINTR)continue;
        if(n<=0)return NativeConfigIo::io_error;
        offset+=static_cast<std::size_t>(n);
    }
    if(!sync(fd.value))return NativeConfigIo::io_error;
    if(replace){
        struct stat now{};if(fstatat(parent,name,&now,AT_SYMLINK_NOFOLLOW)!=0||!same(before,now))return NativeConfigIo::io_error;
    }
    if(publish&&!publish())return NativeConfigIo::invalid;
    if(replace){
        if(renameat(parent,temp.c_str(),parent,name)!=0)return NativeConfigIo::io_error;
    }else if(rename_new(parent,temp.c_str(),parent,name)!=0){
        return errno==EEXIST?NativeConfigIo::exists:NativeConfigIo::io_error;
    }
    cleanup.active=false;return sync(parent)?NativeConfigIo::ok:NativeConfigIo::uncertain;
}
inline std::optional<std::vector<std::string>> entries(int parent){
    auto fd=open_dir(parent,".");if(!fd)return {};
    int raw=std::exchange(fd.value,-1);DIR* d=fdopendir(raw);
    if(!d){(void)close(raw);return {};}
    struct Guard{DIR* d;~Guard(){closedir(d);}} guard{d};
    std::vector<std::string> out;
    for(;;){
        errno=0;auto entry=readdir(d);if(!entry){if(errno)return {};break;}
        std::string_view name=entry->d_name;
        if(name=="."||name=="..")continue;
        if(out.size()>=65536)return {};
        out.emplace_back(name);
    }
    std::sort(out.begin(),out.end());return out;
}
inline std::optional<std::string> quote(std::string_view s){
    if(s.find('\0')!=s.npos)return {};
    return NativeJsonWriter::serialize(NativeJson{std::string(s)});
}
class Writer{
    std::string out_;std::size_t nodes_=0;
    bool append(std::string_view s){if(s.size()>limit-out_.size())return false;out_.append(s);return true;}
    bool key(std::string_view s){auto q=quote(s);return q&&append(*q);}
    bool value(const NativeConfigNode& n,std::size_t depth){
        if(depth>32||++nodes_>65536)return false;
        if(auto t=n.table()){
            if(!append("{"))return false;
            bool first=true;
            for(auto& [k,v]:*t){if(!first&&!append(", "))return false;first=false;if(!key(k)||!append(" = ")||!value(v,depth+1))return false;}
            return append("}");
        }
        if(auto a=n.array()){
            if(!append("["))return false;
            bool first=true;
            for(auto& v:*a){if(!first&&!append(", "))return false;first=false;if(!value(v,depth+1))return false;}return append("]");
        }
        if(auto p=std::get_if<std::string>(&n.value)){auto q=quote(*p);return q&&append(*q);}
        if(auto p=std::get_if<bool>(&n.value))return append(*p?"true":"false");
        if(auto p=std::get_if<std::int64_t>(&n.value))return append(std::to_string(*p));
        auto p=std::get_if<double>(&n.value);if(!p||!std::isfinite(*p))return false;
        char buf[128];auto r=std::to_chars(buf,buf+sizeof buf,*p);
        if(r.ec!=std::errc{})return false;
        std::string_view digits(buf,static_cast<std::size_t>(r.ptr-buf));
        return append(digits)&&(digits.find_first_of(".eE")!=digits.npos||append(".0"));
    }
public:
    static std::optional<std::string> serialize(const NativeConfigState::Values& values){
        Writer w;
        for(auto& [path,n]:values){
            auto parts=native_config_path(path);if(!parts||parts->empty()||!NativeConfigSchema::valid_value(n,0))return {};
            bool first=true;
            for(auto& p:*parts){if(p.wildcard||p.indexer)return {};if(!first&&!w.append("."))return {};first=false;if(!w.key(p.key))return {};}
            if(!w.append(" = ")||!w.value(n,0)||!w.append("\n"))return {};
        }
        return std::move(w.out_);
    }
};
inline std::optional<NativeConfigState> parse(std::string_view text,NativeConfigSchema schema,NativeConfigState::Values parent={}){
    auto root=NativeTomlParser::parse(text);if(!root)return {};
    auto values=native_flatten_config(*root,schema);if(!values)return {};
    NativeConfigState state(std::move(schema),std::move(parent));
    if(!state.apply(*values,true))return {};
    return state;
}
}
// Open root/bot directories are independently admitted by the caller.
// No implicit filesystem access from command requests. Serialize all writes.
class NativeConfigRepository {
    using State=NativeConfigState;using Fd=native_config_io_detail::Fd;
    Fd root_,bots_;std::string root_name_;
    std::optional<State> core_;
    std::map<std::string,std::shared_ptr<State>,std::less<>> cache_;
    State::Values inherited()const{
        State::Values out;if(core_)for(auto& [k,v]:core_->snapshot(true,true))if(k.starts_with("bot."))out.emplace(k.substr(4),v);return out;
    }
public:
    NativeConfigRepository(int root,int bots,std::string name="ts3audiobot.toml")
        :root_(native_config_io_detail::open_dir(root,".")),bots_(native_config_io_detail::open_dir(bots,".")),root_name_(std::move(name)){}
    [[nodiscard]] bool ready()const noexcept{return root_&&bots_&&native_config_io_detail::component(root_name_);}
    [[nodiscard]] NativeConfigIo open_or_create(bool create){
        using namespace native_config_io_detail;
        if(!ready())return NativeConfigIo::invalid;
        std::string text;auto r=read_file(root_.value,root_name_.c_str(),text);
        if(r==NativeConfigIo::missing&&create){
            State state(native_root_schema());auto bytes=Writer::serialize(state.snapshot(true,true));
            if(!bytes)return NativeConfigIo::invalid;
            r=write_file(root_.value,root_name_.c_str(),*bytes,false);
            if(r!=NativeConfigIo::ok)return r;
            core_=std::move(state);
            cache_.clear();
            return r;
        }
        if(r!=NativeConfigIo::ok)return r;
        auto state=parse(text,native_root_schema());if(!state)return NativeConfigIo::invalid;
        core_=std::move(state);cache_.clear();return NativeConfigIo::ok;
    }
    [[nodiscard]] State* core()noexcept{return core_?&*core_:nullptr;}
    [[nodiscard]] NativeConfigIo save_core(){
        using namespace native_config_io_detail;
        if(!ready()||!core_)return NativeConfigIo::invalid;
        auto text=Writer::serialize(core_->snapshot(true,true));if(!text)return NativeConfigIo::invalid;
        auto r=write_file(root_.value,root_name_.c_str(),*text,true);
        if(r==NativeConfigIo::ok)cache_.clear();
        return r;
    }
    [[nodiscard]] std::shared_ptr<State> create_bot()const{
        return core_?std::make_shared<State>(native_bot_schema(),inherited()):nullptr;
    }
    [[nodiscard]] std::shared_ptr<State> get_bot(std::string_view name){
        using namespace native_config_io_detail;
        if(!ready()||!core_||!name_ok(name))return {};
        if(auto it=cache_.find(name);it!=cache_.end())return it->second;
        if(cache_.size()>=4096)return {};
        std::string key(name);auto dir=open_dir(bots_.value,key.c_str());if(!dir)return {};
        std::string text;if(read_file(dir.value,"bot.toml",text)!=NativeConfigIo::ok)return {};
        auto state=parse(text,native_bot_schema(),inherited());if(!state)return {};
        auto item=std::make_shared<State>(std::move(*state));cache_.emplace(std::move(key),item);return item;
    }
    void clear_cache(){cache_.clear();}
    void clear_cache(std::string_view name){auto it=cache_.find(name);if(it!=cache_.end())cache_.erase(it);}
    [[nodiscard]] std::optional<std::vector<std::string>> all_bots(){
        using namespace native_config_io_detail;
        if(!ready()||!core_)return {};
        auto names=entries(bots_.value);if(!names)return {};
        std::vector<std::string> result;
        for(auto& name:*names)if(get_bot(name))result.push_back(name);
        return result;
    }
    [[nodiscard]] NativeConfigIo save_bot(std::string_view name,const State& state,bool replace){
        using namespace native_config_io_detail;
        if(!ready()||!core_||!name_ok(name))return NativeConfigIo::invalid;
        auto values=state.explicit_values();State validated(native_bot_schema(),inherited());
        if(!validated.apply(values,true))return NativeConfigIo::invalid;
        auto text=Writer::serialize(values);if(!text)return NativeConfigIo::invalid;
        std::string key(name);auto dir=open_dir(bots_.value,key.c_str(),!replace);if(!dir)return NativeConfigIo::io_error;
        auto r=write_file(dir.value,"bot.toml",*text,replace);clear_cache(name);
        if(r==NativeConfigIo::ok&&!sync(bots_.value))return NativeConfigIo::uncertain;
        return r;
    }
    [[nodiscard]] NativeConfigIo copy_bot(std::string_view from,std::string_view to){
        using namespace native_config_io_detail;
        if(!ready()||!core_||!name_ok(from)||!name_ok(to))return NativeConfigIo::invalid;
        std::string src(from),dst(to);auto a=open_dir(bots_.value,src.c_str());if(!a)return NativeConfigIo::missing;
        std::string text;auto r=read_file(a.value,"bot.toml",text);if(r!=NativeConfigIo::ok)return r;
        if(!parse(text,native_bot_schema(),inherited()))return NativeConfigIo::invalid;
        auto b=open_dir(bots_.value,dst.c_str(),true);if(!b)return NativeConfigIo::io_error;
        r=write_file(b.value,"bot.toml",text,false);clear_cache(to);
        if(r==NativeConfigIo::ok&&!sync(bots_.value))return NativeConfigIo::uncertain;
        return r;
    }
    [[nodiscard]] NativeConfigIo delete_bot(std::string_view name){
        using namespace native_config_io_detail;
        if(!ready()||!name_ok(name))return NativeConfigIo::invalid;
        std::string key(name);auto dir=open_dir(bots_.value,key.c_str());if(!dir)return NativeConfigIo::io_error;
        struct stat s{};if(fstatat(dir.value,"bot.toml",&s,AT_SYMLINK_NOFOLLOW)!=0)return errno==ENOENT?NativeConfigIo::ok:NativeConfigIo::io_error;
        if(!safe_file(s))return NativeConfigIo::invalid;
        if(unlinkat(dir.value,"bot.toml",0)!=0)return NativeConfigIo::io_error;
        clear_cache(name);if(!sync(dir.value))return NativeConfigIo::uncertain;
        // Never recursively delete unrelated files. Empty directories may be removed.
        if(unlinkat(bots_.value,key.c_str(),AT_REMOVEDIR)!=0&&errno!=ENOTEMPTY&&errno!=EEXIST)return NativeConfigIo::uncertain;
        return sync(bots_.value)?NativeConfigIo::ok:NativeConfigIo::uncertain;
    }
};
// Explicit offline upgrade; caller owns a frozen, trusted bots directory.
// Existing destination files are never overwritten.
struct NativeConfigUpgradeEntry{std::string source;NativeConfigIo status;};
inline std::optional<std::vector<NativeConfigUpgradeEntry>> native_upgrade_bot_layout(int bots){
    using namespace native_config_io_detail;
    auto names=entries(bots);if(!names)return {};
    std::vector<NativeConfigUpgradeEntry> result;
    auto lower=[](std::string s){for(char& c:s)if(c>='A'&&c<='Z')c=static_cast<char>(c+32);return s;};
    for(auto& file:*names){
        auto normalized=lower(file);if(!normalized.starts_with("bot_")||!normalized.ends_with(".toml")||file.size()<=9)continue;
        auto name=file.substr(4,file.size()-9);NativeConfigIo status=NativeConfigIo::invalid;
        struct stat s{};
        if(name_ok(name)&&fstatat(bots,file.c_str(),&s,AT_SYMLINK_NOFOLLOW)==0&&safe_file(s)){
            auto dir=open_dir(bots,name.c_str(),true);
            if(!dir)status=NativeConfigIo::io_error;
            else if(rename_new(bots,file.c_str(),dir.value,"bot.toml")!=0)status=errno==EEXIST?NativeConfigIo::exists:NativeConfigIo::io_error;
            else status=sync(dir.value)&&sync(bots)?NativeConfigIo::ok:NativeConfigIo::uncertain;
        }
        result.push_back({file,status});
    }
    return result;
}
} // namespace mssv
