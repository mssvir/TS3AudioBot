// KBDB legacy JSON compatibility. All file operations use the existing
// directory-relative atomic storage helpers on the serialized storage worker.
#pragma once
#include "mssv/native_config_repository.h"
#include <limits>
#include <set>
#include <span>
#include <algorithm>
namespace mssv {
struct LegacyKbRecord {
    std::int32_t id=0;
    std::string name;
    std::int32_t age=0;
};
class LegacyKbDb {
    using Io=NativeConfigIo;
    int directory_;
    std::string file_;
    static constexpr std::size_t max_rows=12000;
    bool valid_path()const {
        return file_.size()<=200&&native_config_io_detail::component(file_)&&
            native_config_io_detail::safe_dir(directory_);
    }
    static bool valid(const LegacyKbRecord& row) {
        return row.id>0&&row.name.size()<=512&&native_utf8_to_utf16(row.name).has_value();
    }
    static std::optional<std::int32_t> integer(const NativeJson* node) {
        if(!node)return {};
        auto p=std::get_if<std::int64_t>(&node->value);
        if(!p||*p<std::numeric_limits<std::int32_t>::min()||*p>std::numeric_limits<std::int32_t>::max())return {};
        return static_cast<std::int32_t>(*p);
    }
    Io write(std::span<const LegacyKbRecord> rows,bool exists)const {
        if(!valid_path())return Io::invalid;
        auto bytes=encode(rows);
        if(!bytes)return Io::invalid;
        return native_config_io_detail::write_file(directory_,file_.c_str(),*bytes,exists);
    }
public:
    // Borrowed directory descriptor; caller owns its lifetime and exclusive
    // access to this file (including exclusion of the old managed writer).
    LegacyKbDb(int directory,std::string file):directory_(directory),file_(std::move(file)){}
    static std::optional<std::vector<LegacyKbRecord>> decode(std::string_view bytes) {
        auto root=NativeJsonParser::parse(bytes);
        if(!root)return {};
        auto rows=std::get_if<NativeJson::Array>(&root->value);
        if(!rows||rows->size()>max_rows)return {};
        std::vector<LegacyKbRecord> result;
        std::set<std::int32_t> ids;
        result.reserve(rows->size());
        for(const auto& node:*rows) {
            auto id=integer(node.member("Id"));
            auto age=integer(node.member("Age"));
            auto n=node.member("Name");
            auto name=n?std::get_if<std::string>(&n->value):nullptr;
            if(!id||!age||!name)return {};
            LegacyKbRecord row{*id,*name,*age};
            if(!valid(row)||!ids.insert(row.id).second)return {};
            result.push_back(std::move(row));
        }
        return result;
    }
    static std::optional<std::string> encode(std::span<const LegacyKbRecord> rows) {
        if(rows.size()>max_rows)return {};
        NativeJson::Array array;
        std::set<std::int32_t> ids;
        for(const auto& row:rows) {
            if(!valid(row)||!ids.insert(row.id).second)return {};
            array.push_back(NativeJson{NativeJson::Object{
                {"Id",NativeJson{static_cast<std::int64_t>(row.id)}},
                {"Name",NativeJson{row.name}},{"Age",NativeJson{static_cast<std::int64_t>(row.age)}}}});
        }
        return NativeJsonWriter::serialize(NativeJson{std::move(array)});
    }
    Io load(std::vector<LegacyKbRecord>& rows,bool& exists)const {
        if(!valid_path())return Io::invalid;
        std::string bytes;
        auto status=native_config_io_detail::read_file(directory_,file_.c_str(),bytes);
        if(status==Io::missing){rows.clear();exists=false;return Io::ok;}
        if(status!=Io::ok)return status;
        auto decoded=decode(bytes);
        if(!decoded)return Io::invalid;
        rows=std::move(*decoded);
        exists=true;
        return Io::ok;
    }
    Io save(std::span<const LegacyKbRecord> rows)const {
        std::vector<LegacyKbRecord> existing;
        bool exists=false;
        auto status=load(existing,exists);
        if(status!=Io::ok)return status;
        return write(rows,exists);
    }
    Io add(LegacyKbRecord& row)const {
        std::vector<LegacyKbRecord> rows;
        bool exists=false;
        auto status=load(rows,exists);
        if(status!=Io::ok)return status;
        if(rows.size()>=max_rows)return Io::invalid;
        std::int32_t max_id=0;
        for(const auto& r:rows)max_id=std::max(max_id,r.id);
        if(max_id==std::numeric_limits<std::int32_t>::max())return Io::invalid;
        auto next=row;
        next.id=max_id+1;
        if(!valid(next))return Io::invalid;
        rows.push_back(next);
        status=write(rows,exists);
        if(status==Io::ok)row.id=next.id;
        return status;
    }
    Io erase(std::int32_t id)const {
        std::vector<LegacyKbRecord> rows;
        bool exists=false;
        auto status=load(rows,exists);
        if(status!=Io::ok)return status;
        if(!std::erase_if(rows,[&](const auto& row){return row.id==id;}))return Io::missing;
        return write(rows,exists);
    }
    Io update(std::int32_t id,const LegacyKbRecord& value)const {
        std::vector<LegacyKbRecord> rows;
        bool exists=false;
        auto status=load(rows,exists);
        if(status!=Io::ok)return status;
        auto row=std::find_if(rows.begin(),rows.end(),[&](const auto& r){return r.id==id;});
        if(row==rows.end())return Io::missing;
        *row=LegacyKbRecord{id,value.name,value.age};
        return write(rows,exists);
    }
};
} // namespace mssv
