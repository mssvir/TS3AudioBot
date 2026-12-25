// TSLib - Copyright (C) 2017 TSLib contributors.
// Native port of TsCommand and its parameter objects. OSL-3.0.
#pragma once
#include "mssv/ts_command_text.h"
#include "mssv/ts_catalog_types.h"
#include <charconv>
#include <cmath>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

namespace mssv::ts {
namespace command_builder_detail {
inline std::optional<std::string> scalar(std::string_view s){
    if(!command_detail::escaped_size(s))return {};
    return std::string(s);
}
inline std::optional<std::string> scalar(const std::string& s){return scalar(std::string_view(s));}
inline std::optional<std::string> scalar(const char* s){return s?scalar(std::string_view(s)):std::nullopt;}
inline std::optional<std::string> scalar(bool b){return std::string(b?"1":"0");}
template<class T> requires (std::is_integral_v<T> && !std::is_same_v<T,bool>)
inline std::optional<std::string> scalar(T v){
    char b[64];auto r=std::to_chars(b,b+sizeof(b),v);
    if(r.ec!=std::errc{})return {};
    return std::string(b,r.ptr);
}
template<class T> requires std::is_floating_point_v<T>
inline std::optional<std::string> scalar(T v){
    if(!std::isfinite(v))return {};
    char b[128];auto r=std::to_chars(b,b+sizeof(b),v,std::chars_format::general);
    if(r.ec!=std::errc{})return {};
    return std::string(b,r.ptr);
}
template<class T> requires std::is_enum_v<T>
inline std::optional<std::string> scalar(T v){return scalar(static_cast<std::underlying_type_t<T>>(v));}
template<class Tag,class Integer>
inline std::optional<std::string> scalar(catalog::Id<Tag,Integer> v){return scalar(v.value);}
inline std::optional<std::string> scalar(const catalog::Uid& v){return scalar(v.value);}
}
enum class CommandPartType { single,multi,option };
struct CommandParameter {std::string key,value;};
struct CommandMultiParameter {std::string key;std::vector<std::string> values;};
struct CommandOption {std::string name;};
// Owns every parameter. A failed operation leaves the existing command unchanged.
// No raw string injection; options and fields use the same validated wire builder.
// Timestamps must be supplied as integral Unix seconds by the caller.
class TsCommandBuilder {
    std::string name_;
    std::vector<CommandParameter> fields_;
    std::vector<CommandMultiParameter> columns_;
    std::vector<CommandOption> options_;
    std::size_t encoded_size_=0;
    bool expect_response_=true;
    [[nodiscard]] bool key_available(std::string_view key)const noexcept{
        if(!command_detail::name(key)||fields_.size()+columns_.size()>=command_field_limit)return false;
        for(const auto& f:fields_)if(f.key==key)return false;
        for(const auto& c:columns_)if(c.key==key)return false;
        return true;
    }
    [[nodiscard]] bool fits(std::size_t extra)const noexcept{
        return encoded_size_<=command_text_limit&&extra<=command_text_limit-encoded_size_;
    }
public:
    explicit TsCommandBuilder(std::string name):name_(std::move(name)),encoded_size_(name_.size()){}
    [[nodiscard]] const std::string& name()const noexcept{return name_;}
    [[nodiscard]] bool expect_response()const noexcept{return expect_response_;}
    void set_expect_response(bool v)noexcept{expect_response_=v;}
    template<class T> bool add(std::string_view key,const T& value){
        if(!key_available(key))return false;
        auto raw=command_builder_detail::scalar(value);if(!raw)return false;
        auto n=command_detail::escaped_size(*raw);if(!n)return false;
        const auto extra=2+key.size()+*n;
        if(!fits(extra))return false;
        const auto rows=columns_.empty()?0:columns_.front().values.size();
        if(fields_.size()+1+rows*columns_.size()>command_total_field_limit)return false;
        fields_.push_back({std::string(key),std::move(*raw)});
        encoded_size_+=extra;return true;
    }
    template<class T> bool add(std::string_view key,const std::optional<T>& value){
        return !value||add(key,*value);
    }
    template<class Range> bool add_multi(std::string_view key,const Range& values){
        if(!key_available(key))return false;
        CommandMultiParameter column{std::string(key),{}};
        std::size_t extra=0;
        for(const auto& value:values){
            if(column.values.size()>=command_row_limit)return false;
            auto raw=command_builder_detail::scalar(value);if(!raw)return false;
            auto n=command_detail::escaped_size(*raw);if(!n)return false;
            extra+=2+key.size()+*n;
            if(!fits(extra))return false;
            column.values.push_back(std::move(*raw));
        }
        auto rows=column.values.size();
        if(!rows||(!columns_.empty()&&columns_.front().values.size()!=rows))return false;
        if(fields_.size()+rows*(columns_.size()+1)>command_total_field_limit)return false;
        if(columns_.empty())extra+=rows-1;
        if(!fits(extra))return false;
        columns_.push_back(std::move(column));encoded_size_+=extra;return true;
    }
    bool add_option(std::string_view name){
        if(!command_detail::name(name)||options_.size()>=command_field_limit||!fits(2+name.size()))return false;
        for(const auto& o:options_)if(o.name==name)return false;
        options_.push_back({std::string(name)});encoded_size_+=2+name.size();return true;
    }
    [[nodiscard]] std::optional<std::string> serialize()const{
        if(!command_detail::name(name_)||!fits(0))return {};
        std::vector<CommandField> fields;fields.reserve(fields_.size());
        for(const auto& f:fields_)fields.push_back({f.key,f.value});
        std::vector<std::vector<std::string_view>> values(columns_.size());
        std::vector<CommandColumn> columns;columns.reserve(columns_.size());
        for(std::size_t i=0;i<columns_.size();++i){
            for(const auto& v:columns_[i].values)values[i].push_back(v);
            columns.push_back({columns_[i].key,values[i]});
        }
        std::vector<std::string_view> options;options.reserve(options_.size());
        for(const auto& o:options_)options.push_back(o.name);
        std::string result(encoded_size_,'\0');
        auto n=build_multi_command_text(name_,fields,columns,options,std::span<char>(result.data(),result.size()));
        if(!n)return {};
        result.resize(*n);return result;
    }
};
}
