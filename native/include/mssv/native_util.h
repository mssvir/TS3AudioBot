// TS3AudioBot contributors. Licensed under OSL-3.0.
#pragma once
#include "mssv/native_result.h"
#include <array>
#include <bit>
#include <cstdint>
#include <functional>
#include <iterator>
#include <optional>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>
namespace mssv {
inline std::string native_format_bytes(std::int64_t bytes){
    constexpr std::array<std::string_view,7> suffix{"B","KB","MB","GB","TB","PB","EB"};
    auto magnitude=bytes<0?std::uint64_t{0}-static_cast<std::uint64_t>(bytes):static_cast<std::uint64_t>(bytes);
    unsigned order=0;
    while(magnitude>=1024&&order+1<suffix.size()){magnitude>>=10;++order;}
    return std::to_string(bytes>>(10*order))+std::string(suffix[order]);
}
inline std::string native_seed_text(std::int32_t seed){
    auto value=static_cast<std::uint32_t>(seed);std::string out;out.reserve(7);
    while(value&&out.size()<7){--value;auto r=value%26;out.push_back(static_cast<char>('a'+r));value/=26;}
    return out;
}
inline std::int32_t native_text_seed(std::u16string_view seed)noexcept{
    constexpr std::array<std::uint32_t,7> powers{1,26,676,17576,456976,11881376,308915776};
    std::uint32_t result=0;
    for(std::size_t i=0;i<seed.size();++i)
        result+=static_cast<std::uint32_t>(static_cast<std::int32_t>(seed[i])-u'a'+1)*powers[i%7];
    return std::bit_cast<std::int32_t>(result);
}
enum class NativeFilenameError{empty,too_long,invalid_character};
inline std::optional<NativeFilenameError> native_safe_filename(std::u16string_view name)noexcept{
    bool white=true;
    for(auto c:name)if(c!=u' '&&!(c>=9&&c<=13)&&c!=0x85&&c!=0xa0&&c!=0x1680&&
        !(c>=0x2000&&c<=0x200a)&&c!=0x2028&&c!=0x2029&&c!=0x202f&&c!=0x205f&&c!=0x3000){white=false;break;}
    if(white)return NativeFilenameError::empty;
    if(name.size()>64)return NativeFilenameError::too_long;
    for(auto c:name)if(!((c>=u'a'&&c<=u'z')||(c>=u'A'&&c<=u'Z')||
        (c>=u'0'&&c<=u'9')||c==u'_'||c==u'-'))return NativeFilenameError::invalid_character;
    return {};
}
template<class Range,class Selector> auto native_select_ok(const Range& range,Selector selector){
    using R=std::remove_cvref_t<decltype(std::invoke(selector,*std::begin(range)))>;
    using V=std::remove_cvref_t<decltype(std::declval<R&&>().value())>;
    std::vector<V> out;
    for(const auto& item:range){auto result=std::invoke(selector,item);if(result.ok())out.push_back(std::move(result).value());}
    return out;
}
template<class Map,class Key> auto& native_get_or_new(Map& map,Key&& key){
    return map.try_emplace(std::forward<Key>(key)).first->second;
}
template<class Func> auto native_try_value(Func&& func)->std::optional<std::remove_cvref_t<std::invoke_result_t<Func>>>{
    try{return std::invoke(std::forward<Func>(func));}catch(...){return {};}
}
} // namespace mssv
