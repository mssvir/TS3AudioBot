// TSLib contributors. Licensed under OSL-3.0.
#pragma once
#include "mssv/ts_helper_values.h"
#include "mssv/native_json.h"
#include <openssl/rand.h>
#include <algorithm>
#include <array>
#include <limits>
#include <span>
#include <type_traits>
namespace mssv::ts {
inline constexpr bool is_linux=
#if defined(__linux__)
true;
#else
false;
#endif
inline constexpr std::chrono::sys_seconds unix_time_start{};
inline std::optional<std::uint32_t> to_unix(std::chrono::sys_seconds value)noexcept{
    auto sec=value.time_since_epoch().count();if(sec<0||static_cast<std::uint64_t>(sec)>UINT32_MAX)return {};
    return static_cast<std::uint32_t>(sec);
}
inline std::chrono::sys_seconds from_unix(std::uint32_t value)noexcept{return unix_time_start+std::chrono::seconds(value);}
inline std::optional<std::uint32_t> unix_now()noexcept{return to_unix(std::chrono::floor<std::chrono::seconds>(std::chrono::system_clock::now()));}
inline std::chrono::system_clock::time_point utc_now()noexcept{return std::chrono::system_clock::now();}
inline std::optional<int> math_mod(int x,int mod)noexcept{
    if(mod<=0)return {};auto remainder=x%mod;return remainder<0?remainder+mod:remainder;
}
template<class T>requires(std::is_arithmetic_v<T>)
inline T native_clamp(T value,T minimum,T maximum){return std::min(std::max(value,minimum),maximum);}
template<class E>requires std::is_enum_v<E>
inline std::vector<E> get_flags(E input,std::span<const E> declared){
    using U=std::make_unsigned_t<std::underlying_type_t<E>>;
    std::vector<E> result;auto v=static_cast<U>(input);
    for(auto flag:declared){auto bits=static_cast<U>(flag);if((v&bits)==bits)result.push_back(flag);}return result;
}
inline std::optional<std::size_t> random_index(std::size_t count)noexcept{
    if(!count)return {};if(count==1)return 0;
    const auto bound=static_cast<std::uint64_t>(count);
    const auto threshold=(std::uint64_t{0}-bound)%bound;
    for(unsigned attempt=0;attempt<64;++attempt){
        std::uint64_t value=0;if(RAND_bytes(reinterpret_cast<unsigned char*>(&value),sizeof value)!=1)return {};
        if(value>=threshold)return static_cast<std::size_t>(value%bound);
    }return {};
}
template<class T>inline const T* pick_random(std::span<const T> items)noexcept{
    auto i=random_index(items.size());return i?&items[*i]:nullptr;
}
// Explicit owner-local logging tag; do not mutate a process-global bot ID.
struct NativeLogContext {std::string bot_id;void set(LogId id){bot_id=id.text();}void set(std::string id){bot_id=std::move(id);}};
}
