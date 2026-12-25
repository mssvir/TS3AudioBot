// Native replacements for managed-only range, duration and dictionary helpers.
#pragma once
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>
namespace mssv {
struct NativeIndex {
    std::size_t value=0;bool from_end=false;
    bool operator==(const NativeIndex&)const=default;
    std::optional<std::size_t> offset(std::size_t length)const noexcept{
        if(value>length)return {};
        return from_end?length-value:value;
    }
    std::string text()const{return (from_end?"^":"")+std::to_string(value);}
};
struct NativeRange {
    NativeIndex start{},end{0,true};
    bool operator==(const NativeRange&)const=default;
    std::optional<std::pair<std::size_t,std::size_t>> offset_length(std::size_t length)const noexcept{
        auto a=start.offset(length),b=end.offset(length);
        if(!a||!b||*a>*b)return {};
        return std::pair{*a,*b-*a};
    }
    std::string text()const{return start.text()+".."+end.text();}
    template<class T> std::optional<std::span<T>> slice(std::span<T> source)const noexcept{
        auto r=offset_length(source.size());if(!r)return {};
        return source.subspan(r->first,r->second);
    }
    template<class T> std::optional<std::vector<T>> copy(std::span<const T> source)const{
        auto r=slice(source);if(!r)return {};
        if(r->empty())return std::vector<T>{};
        return std::vector<T>(r->begin(),r->end());
    }
};
inline std::optional<std::int64_t> native_divide_ticks(std::int64_t ticks,double divisor)noexcept{
    if(!std::isfinite(divisor)||divisor==0.)return {};
    auto result=static_cast<double>(ticks)/divisor;
    constexpr double limit=9223372036854775808.;
    if(!std::isfinite(result)||result>=limit||result< -limit)return {};
    return static_cast<std::int64_t>(result);
}
template<class Map,class Key> auto native_remove_value(Map& map,const Key& key)->std::optional<typename Map::mapped_type>{
    auto it=map.find(key);if(it==map.end())return {};
    auto result=std::move(it->second);map.erase(it);return result;
}
}
