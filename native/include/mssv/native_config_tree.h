// TS3AudioBot - An advanced Musicbot for Teamspeak 3
// Copyright (C) 2017 TS3AudioBot contributors
// Native configuration value tree, path selection and transactional updates.
// Licensed under the Open Software License v. 3.0.
#pragma once
#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <variant>
#include <vector>
#include <utility>
namespace mssv {
struct NativeConfigNode {
    using Array=std::vector<NativeConfigNode>;
    using Table=std::map<std::string,NativeConfigNode,std::less<>>;
    using Value=std::variant<bool,std::int64_t,double,std::string,Array,Table>;
    Value value=Table{};
    [[nodiscard]] const Table* table()const noexcept{return std::get_if<Table>(&value);}
    [[nodiscard]] Table* table()noexcept{return std::get_if<Table>(&value);}
    [[nodiscard]] const Array* array()const noexcept{return std::get_if<Array>(&value);}
    [[nodiscard]] const NativeConfigNode* child(std::string_view key)const noexcept{
        auto t=table();if(!t)return nullptr;
        auto it=t->find(key);return it==t->end()?nullptr:&it->second;
    }
};
struct NativeConfigPathPart {
    std::string key;
    bool wildcard=false,indexer=false;
};
[[nodiscard]] inline std::optional<std::vector<NativeConfigPathPart>> native_config_path(std::string_view path){
    std::vector<NativeConfigPathPart> parts;
    if(path.size()>4096)return {};
    if(path.empty())return parts;
    auto valid=[](std::string_view k){return !k.empty()&&k.size()<=256&&k.find_first_of(".[]*") == k.npos&&k.find('\0')==k.npos;};
    bool identifier=true;
    while(!path.empty()){
        if(parts.size()>=64)return {};
        if(identifier){
            auto end=path.find_first_of(".[]");
            auto key=path.substr(0,end);
            if(key!="*"&&!valid(key))return {};
            parts.push_back({std::string(key),key=="*",false});
            path.remove_prefix(key.size());identifier=false;
        }else if(path.front()=='['){
            auto end=path.find(']');
            if(end==path.npos)return {};
            auto key=path.substr(1,end-1);
            if(key!="*"&&!valid(key))return {};
            parts.push_back({std::string(key),key=="*",true});
            path.remove_prefix(end+1);
        }else if(path.front()=='.'){
            path.remove_prefix(1);identifier=true;
            if(path.empty())return {};
        }else return {};
    }
    return parts;
}
[[nodiscard]] inline std::optional<std::vector<const NativeConfigNode*>> native_config_select(
    const NativeConfigNode& root,std::string_view path){
    auto parts=native_config_path(path);if(!parts)return {};
    std::vector<const NativeConfigNode*> current{&root};
    for(const auto& part:*parts){
        std::vector<const NativeConfigNode*> next;
        auto add=[&](const NativeConfigNode* p){if(!p)return true;if(next.size()>=4096)return false;next.push_back(p);return true;};
        for(auto* node:current){
            if(auto table=node->table()){
                if(part.wildcard){for(const auto& [key,value]:*table){(void)key;if(!add(&value))return {};}}
                else if(!add(node->child(part.key)))return {};
            }else if(part.indexer){
                if(auto array=node->array()){
                    if(part.wildcard){for(const auto& value:*array)if(!add(&value))return {};}
                    else{
                        std::size_t i=0;auto [end,ec]=std::from_chars(part.key.data(),part.key.data()+part.key.size(),i);
                        if(ec!=std::errc{}||end!=part.key.data()+part.key.size())return {};
                        if(i<array->size()&&!add(&(*array)[i]))return {};
                    }
                }
            }
        }
        current=std::move(next);
    }
    return current;
}
struct NativeConfigField {
    NativeConfigNode fallback;
    bool read_only=false,secret=false,scalar_as_array=false;
    std::function<bool(const NativeConfigNode&)> validate;
    std::string documentation;
};
class NativeConfigSchema {
public:
    using Fields=std::map<std::string,NativeConfigField,std::less<>>;
    [[nodiscard]] bool add(std::string key,NativeConfigField field){
        auto path=native_config_path(key);
        if(!path||path->empty()||fields_.size()>=4096)return false;
        for(auto& p:*path)if(p.wildcard||p.indexer)return false;
        if(!valid_value(field.fallback,0))return false;
        if(field.validate&&!field.validate(field.fallback))return false;
        return fields_.emplace(std::move(key),std::move(field)).second;
    }
    [[nodiscard]] const Fields& fields()const noexcept{return fields_;}
    [[nodiscard]] const NativeConfigField* field(std::string_view name)const noexcept{
        auto it=fields_.find(name);return it==fields_.end()?nullptr:&it->second;
    }
    static bool valid_value(const NativeConfigNode& n,std::size_t depth){
        if(depth>32)return false;
        if(auto s=std::get_if<std::string>(&n.value))return s->size()<=65536&&s->find('\0')==s->npos;
        if(auto f=std::get_if<double>(&n.value))return std::isfinite(*f);
        if(auto a=n.array()){if(a->size()>4096)return false;for(auto& x:*a)if(!valid_value(x,depth+1))return false;}
        if(auto t=n.table()){if(t->size()>4096)return false;for(auto& [k,x]:*t)if(k.empty()||k.size()>256||k.find('\0')!=k.npos||!valid_value(x,depth+1))return false;}
        return true;
    }
private:Fields fields_;
};
// Flat explicit values are layered over immutable admitted parent values
// and defaults. Filesystem persistence and change dispatch are owner duties.
class NativeConfigState {
public:
    using Values=std::map<std::string,NativeConfigNode,std::less<>>;
    explicit NativeConfigState(NativeConfigSchema schema,Values parent={}):schema_(std::move(schema)),parent_(std::move(parent)){}
    [[nodiscard]] const NativeConfigNode* get(std::string_view name)const noexcept{
        auto f=schema_.field(name);if(!f)return nullptr;
        if(auto it=local_.find(name);it!=local_.end())return &it->second;
        if(auto it=parent_.find(name);it!=parent_.end())return &it->second;
        return &f->fallback;
    }
    [[nodiscard]] const Values& explicit_values()const noexcept{return local_;}
    [[nodiscard]] bool apply(const Values& patch,bool administrator_file=false){
        auto next=local_;
        for(const auto& [key,input]:patch){
            auto f=schema_.field(key);
            if(!f||f->read_only||(!administrator_file&&f->secret)||!NativeConfigSchema::valid_value(input,0))return false;
            auto value=input;
            if(f->scalar_as_array&&!value.array())value.value=NativeConfigNode::Array{input};
            if(value.value.index()!=f->fallback.value.index()){
                if(std::holds_alternative<double>(f->fallback.value)&&std::holds_alternative<std::int64_t>(value.value))
                    value.value=static_cast<double>(std::get<std::int64_t>(value.value));
                else return false;
            }
            if(f->validate&&!f->validate(value))return false;
            next.insert_or_assign(key,std::move(value));
        }
        local_.swap(next);return true;
    }
    [[nodiscard]] bool clear(std::string_view key,bool administrator_file=false){
        auto f=schema_.field(key);
        if(!f||f->read_only||(!administrator_file&&f->secret))return false;
        auto it=local_.find(key);if(it!=local_.end())local_.erase(it);return true;
    }
    [[nodiscard]] Values snapshot(bool include_defaults,bool include_secrets=false)const{
        Values result;
        for(auto& [key,f]:schema_.fields()){
            if(f.read_only||(!include_secrets&&f.secret))continue;
            if(include_defaults)result.emplace(key,*get(key));
            else if(auto it=local_.find(key);it!=local_.end())result.emplace(key,it->second);
        }
        return result;
    }
private:NativeConfigSchema schema_;Values parent_,local_;
};
} // namespace mssv
