// TS3AudioBot contributors. Licensed under OSL-3.0.
// Bounded native document store; separate from historical LiteDB files.
// Large history and credential persistence remain specialized backends.
#pragma once
#include "mssv/native_config_repository.h"
#include "mssv/native_json.h"
#include <sys/file.h>
#include <set>
#include <span>
#include <limits>
namespace mssv {
struct NativeDbMetaData {
    std::string id;
    std::int32_t version=0;
    std::optional<std::string> custom_data;
};
class NativeDbStore {
    using Object=NativeJson::Object;
    using Fd=native_config_io_detail::Fd;
    static constexpr const char* filename="native-documents.v1.json";
    static constexpr std::string_view metadata="dbmeta";
    Fd dir_;
    Object collections_;
    bool ready_=false;
    std::uint64_t revision_=0; // object-lifetime scoped, never persisted or reused on reopen
    static bool valid_key(std::string_view s,std::size_t max)noexcept{
        if(s.empty()||s.size()>max||s.find('\0')!=s.npos)return false;
        return ts_valid(s);
    }
    static bool ts_valid(std::string_view s)noexcept{
        for(std::size_t p=0;p<s.size();){std::uint32_t cp;if(!native_json_detail::utf8_unit(s,p,cp)||cp<32||cp==127)return false;}return true;
    }
    static bool valid_collections(const Object& collections){
        if(collections.size()>128)return false;
        for(auto& [key,collection]:collections){
            auto rows=std::get_if<Object>(&collection.value);
            if(!valid_key(key,128)||!rows||rows->size()>16384)return false;
            for(auto& [id,row]:*rows)if(!valid_key(id,256)||!std::holds_alternative<Object>(row.value))return false;
        }return true;
    }
    static std::optional<Object> decode(std::string_view raw){
        auto root=NativeJsonParser::parse(raw);if(!root)return {};
        auto version=root->member("format"),c=root->member("collections");
        if(!version||!c)return {};
        auto v=std::get_if<std::int64_t>(&version->value);auto obj=std::get_if<Object>(&c->value);
        if(!v||*v!=1||!obj||!valid_collections(*obj))return {};
        return *obj;
    }
    static std::optional<std::string> encode(const Object& collections){
        if(!valid_collections(collections))return {};
        return NativeJsonWriter::serialize(NativeJson{Object{
            {"format",NativeJson{std::int64_t{1}}},{"collections",NativeJson{collections}}}});
    }
    NativeConfigIo publish(Object next,bool replace){
        using namespace native_config_io_detail;
        if(!ready_||revision_==std::numeric_limits<std::uint64_t>::max())return NativeConfigIo::invalid;
        auto raw=encode(next);if(!raw)return NativeConfigIo::invalid;
        auto result=write_file(dir_.value,filename,*raw,replace);
        if(result==NativeConfigIo::ok){collections_.swap(next);++revision_;}
        else if(result==NativeConfigIo::uncertain)ready_=false;
        return result;
    }
    static Object* get_collection(Object& collections,std::string_view name){
        auto i=collections.find(name);if(i==collections.end())return nullptr;
        return std::get_if<Object>(&i->second.value);
    }
public:
    // Read-only validation of an offline native document file. No flock,
    // database creation, metadata insertion or service startup.
    [[nodiscard]] static NativeConfigIo probe_offline(int directory,const char* name=filename){
        using namespace native_config_io_detail;
        if(!name||!component(name))return NativeConfigIo::invalid;
        std::string raw;auto status=read_file(directory,name,raw);
        if(status!=NativeConfigIo::ok)return status;
        return decode(raw)?NativeConfigIo::ok:NativeConfigIo::invalid;
    }
    // Single owner, dedicated 0700 directory, no live LiteDB access.
    explicit NativeDbStore(int dir):dir_(native_config_io_detail::open_dir(dir,".")){}
    NativeDbStore(const NativeDbStore&)=delete;NativeDbStore& operator=(const NativeDbStore&)=delete;
    [[nodiscard]] bool ready()const noexcept{return ready_;}
    [[nodiscard]] NativeConfigIo open(bool create){
        using namespace native_config_io_detail;
        if(ready_)return NativeConfigIo::ok;
        if(revision_==std::numeric_limits<std::uint64_t>::max())return NativeConfigIo::invalid;
        struct stat d{};if(!dir_||fstat(dir_.value,&d)!=0||(d.st_mode&0777)!=0700||
            flock(dir_.value,LOCK_EX|LOCK_NB)!=0)return NativeConfigIo::invalid;
        struct stat f{};if(fstatat(dir_.value,filename,&f,AT_SYMLINK_NOFOLLOW)==0&&(f.st_mode&0077))return NativeConfigIo::invalid;
        std::string raw;auto result=read_file(dir_.value,filename,raw);
        if(result==NativeConfigIo::missing&&create){ready_=true;result=publish({},false);if(result!=NativeConfigIo::ok)ready_=false;return result;}
        if(result!=NativeConfigIo::ok)return result;
        auto decoded=decode(raw);if(!decoded)return NativeConfigIo::invalid;
        collections_=std::move(*decoded);ready_=true;++revision_;return NativeConfigIo::ok;
    }
    [[nodiscard]] const NativeJson* find(std::string_view collection,std::string_view id)const noexcept{
        if(!ready_)return nullptr;
        auto c=collections_.find(collection);if(c==collections_.end())return nullptr;
        return c->second.member(id);
    }
    [[nodiscard]] std::optional<std::vector<std::pair<std::string,NativeJson>>> rows(std::string_view collection)const{
        if(!ready_||!valid_key(collection,128))return {};
        std::vector<std::pair<std::string,NativeJson>> result;
        auto it=collections_.find(collection);if(it==collections_.end())return result;
        auto obj=std::get_if<Object>(&it->second.value);if(!obj)return {};
        result.assign(obj->begin(),obj->end());return result;
    }
    // Tickets are meaningful only on this serialized store instance.
    // A caller must not hold borrowed row pointers across mutations.
    [[nodiscard]] std::optional<std::uint64_t> revision()const noexcept{
        return ready_?std::optional<std::uint64_t>(revision_):std::nullopt;
    }
    struct Mutation {
        std::string collection,id;
        std::optional<NativeJson> row; // nullopt erases an existing row
        bool require_existing=false;
    };
    // One staged document, one fsync/rename publication, no partial updates.
    // A stale ticket returns invalid; uncertain requires explicit reopen and
    // reconciliation, never automatic retry of a non-idempotent operation.
    [[nodiscard]] NativeConfigIo commit(std::uint64_t expected,std::span<const Mutation> mutations){
        if(!ready_||expected!=revision_||mutations.empty()||mutations.size()>256)return NativeConfigIo::invalid;
        std::set<std::pair<std::string,std::string>> keys;
        for(const auto& m:mutations){
            if(!valid_key(m.collection,128)||!valid_key(m.id,256)||
                !keys.emplace(m.collection,m.id).second||
                (m.row&&!std::holds_alternative<Object>(m.row->value)))return NativeConfigIo::invalid;
            if((m.require_existing||!m.row)&&!find(m.collection,m.id))return NativeConfigIo::missing;
        }
        Object next=collections_;
        for(const auto& m:mutations){
            if(m.row){
                auto c=next.try_emplace(m.collection,NativeJson{Object{}}).first;
                auto obj=std::get_if<Object>(&c->second.value);
                if(!obj)return NativeConfigIo::invalid;
                obj->insert_or_assign(m.id,*m.row);
            }else{
                auto obj=get_collection(next,m.collection);
                if(!obj)return NativeConfigIo::invalid;
                obj->erase(m.id);
            }
        }
        return publish(std::move(next),true);
    }
    [[nodiscard]] NativeConfigIo upsert(std::string_view collection,std::string_view id,NativeJson row){
        if(!ready_||!valid_key(collection,128)||!valid_key(id,256)||!std::holds_alternative<Object>(row.value))return NativeConfigIo::invalid;
        Object next=collections_;
        auto c=next.try_emplace(std::string(collection),NativeJson{Object{}}).first;
        auto obj=std::get_if<Object>(&c->second.value);if(!obj)return NativeConfigIo::invalid;
        obj->insert_or_assign(std::string(id),std::move(row));return publish(std::move(next),true);
    }
    [[nodiscard]] NativeConfigIo erase(std::string_view collection,std::string_view id){
        if(!ready_)return NativeConfigIo::invalid;
        Object next=collections_;auto obj=get_collection(next,collection);if(!obj)return NativeConfigIo::missing;
        auto it=obj->find(id);if(it==obj->end())return NativeConfigIo::missing;
        obj->erase(it);return publish(std::move(next),true);
    }
    [[nodiscard]] NativeConfigIo drop_collection(std::string_view name){
        if(!ready_)return NativeConfigIo::invalid;
        Object next=collections_;auto it=next.find(name);if(it==next.end())return NativeConfigIo::ok;
        next.erase(it);return publish(std::move(next),true);
    }
    [[nodiscard]] bool checkpoint()const noexcept{return ready_&&native_config_io_detail::sync(dir_.value);}
    [[nodiscard]] NativeConfigIo update_metadata(const NativeDbMetaData& m){
        return upsert(metadata,m.id,NativeJson{Object{{"Version",NativeJson{static_cast<std::int64_t>(m.version)}},
            {"CustomData",m.custom_data?NativeJson{*m.custom_data}:NativeJson{}}}});
    }
    [[nodiscard]] std::optional<NativeDbMetaData> get_metadata(std::string_view name){
        if(!ready_||!valid_key(name,256))return {};
        auto row=find(metadata,name);
        if(!row){
            NativeDbMetaData m{std::string(name),0,{}};
            if(update_metadata(m)!=NativeConfigIo::ok)return {};
            return m;
        }
        auto v=row->member("Version"),c=row->member("CustomData");if(!v||!c)return {};
        auto version=std::get_if<std::int64_t>(&v->value);if(!version||*version<INT32_MIN||*version>INT32_MAX)return {};
        NativeDbMetaData m{std::string(name),static_cast<std::int32_t>(*version),{}};
        if(auto text=std::get_if<std::string>(&c->value))m.custom_data=*text;
        else if(!std::holds_alternative<std::nullptr_t>(c->value))return {};
        return m;
    }
};
enum class NativeUpgradeResult {current,advanced,unsupported_version,storage_error};
inline NativeUpgradeResult native_perform_core_upgrades(NativeDbStore& database){
    constexpr int current=1;
    auto metadata=database.get_metadata("core");if(!metadata)return NativeUpgradeResult::storage_error;
    if(metadata->version==current)return NativeUpgradeResult::current;
    if(metadata->version!=0)return NativeUpgradeResult::unsupported_version;
    metadata->version=current;
    return database.update_metadata(*metadata)==NativeConfigIo::ok?NativeUpgradeResult::advanced:NativeUpgradeResult::storage_error;
}
} // namespace mssv
