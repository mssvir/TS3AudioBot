// TSLib - Copyright (C) 2017 TSLib contributors.
// Native schema-driven message conversion and shared-field expansion. OSL-3.0.
#pragma once
#include "mssv/ts_message_catalog.h"
#include "mssv/ts_command_text.h"
#include "mssv/ts_permission_transform.h"
#include <charconv>
#include <cmath>
#include <map>
#include <string>
#include <variant>
#include <vector>
namespace mssv::ts::messages {
using Value=std::variant<std::string,bool,std::uint64_t,std::int64_t,double,catalog::TsPermission,
    std::vector<std::uint64_t>,std::vector<std::string>>;
struct Message {
    const MessageSchema* schema=nullptr;
    std::map<std::string_view,Value,std::less<>> members;
};
using RawResponse=std::map<std::string,std::string,std::less<>>;
namespace decode_detail {
template<class T>std::optional<T> number(std::string_view v){
    if(v.empty())return {};
    T n{};auto r=std::from_chars(v.data(),v.data()+v.size(),n);
    if(r.ec!=std::errc{}||r.ptr!=v.data()+v.size())return {};
    return n;
}
inline std::optional<std::string> unescape(std::string_view v){
    std::string s(v.size(),'\0');
    auto n=unescape_command_value(v,std::span<char>(s.data(),s.size()));
    if(!n)return {};
    s.resize(*n);return s;
}
template<class T,class Convert>std::optional<std::vector<T>> list(std::string_view v,Convert convert){
    std::vector<T> out;
    if(v.empty())return out;
    while(true){
        if(out.size()>=4096)return {};
        auto pos=v.find(',');auto n=convert(v.substr(0,pos));
        if(!n)return {};
        out.push_back(std::move(*n));
        if(pos==v.npos)break;
        v.remove_prefix(pos+1);
    }
    return out;
}
inline std::optional<Value> convert(FieldKind kind,std::string_view raw,const catalog::PermissionTransform* permission){
    switch(kind){
        case FieldKind::text:{auto x=unescape(raw);if(x)return Value{std::move(*x)};return {};}
        // Deliberately strict boolean input, unlike the permissive managed first-byte rule.
        case FieldKind::boolean:if(raw=="1")return Value{true};if(raw=="0")return Value{false};return {};
        case FieldKind::u8:{auto n=number<std::uint8_t>(raw);if(n)return Value{std::uint64_t(*n)};return {};}
        case FieldKind::u16:{auto n=number<std::uint16_t>(raw);if(n)return Value{std::uint64_t(*n)};return {};}
        case FieldKind::u32:case FieldKind::unix_seconds:{auto n=number<std::uint32_t>(raw);if(n)return Value{std::uint64_t(*n)};return {};}
        case FieldKind::u64:{auto n=number<std::uint64_t>(raw);if(n)return Value{*n};return {};}
        case FieldKind::i32:{auto n=number<std::int32_t>(raw);if(n)return Value{std::int64_t(*n)};return {};}
        case FieldKind::i64:{auto n=number<std::int64_t>(raw);if(n)return Value{*n};return {};}
        case FieldKind::f32:{auto n=number<float>(raw);if(n&&std::isfinite(*n))return Value{double(*n)};return {};}
        case FieldKind::seconds:case FieldKind::milliseconds:{auto n=number<double>(raw);if(n&&std::isfinite(*n))return Value{*n};return {};}
        case FieldKind::permission:{
            auto n=number<std::uint16_t>(raw);if(!n||!permission)return {};
            auto p=permission->name(*n);if(p)return Value{*p};return {};
        }
        case FieldKind::ids:{auto x=list<std::uint64_t>(raw,number<std::uint64_t>);if(x)return Value{std::move(*x)};return {};}
        case FieldKind::texts:{auto x=list<std::string>(raw,unescape);if(x)return Value{std::move(*x)};return {};}
    }
    return {};
}
}
// Explicit message schema selected by the protocol owner, never guessed
// from arbitrary text. Unknown fields are ignored as in managed SetField.
// Invalid known values fail decoding. Missing fields are not fabricated.
// Units and declared managed type remain accessible in the field catalog.
[[nodiscard]] inline std::optional<std::vector<Message>> decode(std::string_view text,
    CommandTextKind kind,const MessageSchema& schema,const catalog::PermissionTransform* permission=nullptr){
    if(find_schema(schema.name)!=&schema)return {};
    ParsedCommandText p{};
    if(!parse_command_text(text,kind,p,nullptr,CommandTextDialect::server_empty_fields)||p.option_count)return {};
    if(kind==CommandTextKind::response&&!schema.response)return {};
    if(kind==CommandTextKind::named){
        const auto client=route(p.name,Direction::to_client),server=route(p.name,Direction::to_server);
        if(!schema.notification||(client!=&schema&&server!=&schema))return {};
    }
    std::size_t prefix=0;
    if(p.row_count>1){auto n=shared_command_prefix(p);if(!n)return {};prefix=*n;}
    const auto defs=schema_fields(schema);
    std::vector<Message> out;
    const auto count=p.row_count?p.row_count:(kind==CommandTextKind::named?1u:0u);
    for(std::size_t i=0;i<count;++i){
        Message msg{&schema,{}};
        auto insert=[&](const CommandField& f,bool shared){
            for(const auto& d:defs)if(d.wire==f.key){
                if(shared&&!d.share)return true;
                auto v=decode_detail::convert(d.kind,f.value,permission);
                if(!v)return false;
                msg.members.insert_or_assign(d.member,std::move(*v));return true;
            }
            return true;
        };
        if(i)for(std::size_t j=0;j<prefix;++j)if(!insert(p.fields[j],true))return {};
        const auto row=p.rows[i];
        for(std::size_t j=0;j<row.count;++j)if(!insert(p.fields[row.first+j],false))return {};
        out.push_back(std::move(msg));
    }
    return out;
}
// Raw response dictionaries preserve escaped values as in ResponseDictionary.cs.
// Shared leading values are duplicated only according to managed prefix rules.
[[nodiscard]] inline std::optional<std::vector<RawResponse>> decode_raw_response(std::string_view text){
    ParsedCommandText p{};
    if(!parse_command_text(text,CommandTextKind::response,p,nullptr,CommandTextDialect::server_empty_fields))return {};
    auto prefix=shared_command_prefix(p);if(!prefix)return {};
    std::vector<RawResponse> out;
    for(std::size_t i=0;i<p.row_count;++i){
        RawResponse row;
        auto put=[&](const CommandField& f){row.emplace(std::string(f.key),std::string(f.value));};
        if(i)for(std::size_t j=0;j<*prefix;++j)put(p.fields[j]);
        const auto r=p.rows[i];
        for(std::size_t j=0;j<r.count;++j)put(p.fields[r.first+j]);
        out.push_back(std::move(row));
    }
    return out;
}
}
