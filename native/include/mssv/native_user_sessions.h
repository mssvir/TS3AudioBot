// TS3AudioBot contributors. Licensed under OSL-3.0.
#pragma once
#include "mssv/token_expiry.h"
#include <any>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <optional>
#include <cstdint>
#include <limits>
namespace mssv {
// Session is scoped to an authenticated connection epoch and client ID;
// not an authentication credential. All calls are serialized by the bot.
// No response callback may reenter the same session or retain borrowed data.
class NativeUserSession {
    std::map<std::string,std::any,std::less<>> values_;
public:
    using Response=std::function<std::optional<std::string>(std::string_view)>;
    static constexpr std::size_t max_entries=64,max_key=128;
    template<class T> const T* get(std::string_view key)const noexcept{
        auto i=values_.find(key);return i==values_.end()?nullptr:std::any_cast<T>(&i->second);
    }
    template<class T> bool set(std::string_view key,T value){
        if(key.empty()||key.size()>max_key)return false;
        auto it=values_.find(key);
        if(it==values_.end()&&values_.size()>=max_entries)return false;
        std::any next(std::move(value));
        if(it==values_.end())values_.emplace(std::string(key),std::move(next));
        else it->second.swap(next);
        return true;
    }
    void erase(std::string_view key)noexcept{
        auto i=values_.find(key);if(i!=values_.end())values_.erase(i);
    }
    bool set_response(Response response){return response&&set("response",std::move(response));}
    void clear_response()noexcept{erase("response");}
    const Response* response_processor()const noexcept{return get<Response>("response");}
};
class NativeAnonymousSession final:public NativeUserSession {};
class NativeSessionManager {
    struct Slot {std::uint64_t generation;std::unique_ptr<NativeUserSession> value;};
    std::map<std::uint16_t,Slot> sessions_;
    std::uint64_t epoch_=0,serial_=0;
public:
    struct Handle {std::uint64_t epoch=0,generation=0;std::uint16_t client=0;};
    static constexpr std::size_t max_sessions=4096;
    bool begin(std::uint64_t epoch)noexcept{
        if(!epoch||epoch<=epoch_)return false;
        sessions_.clear();epoch_=epoch;serial_=0;return true;
    }
    void clear()noexcept{sessions_.clear();}
    std::optional<Handle> get_or_create(std::uint64_t epoch,std::uint16_t client){
        if(!epoch||epoch!=epoch_||!client)return {};
        if(auto i=sessions_.find(client);i!=sessions_.end())return Handle{epoch,i->second.generation,client};
        if(sessions_.size()>=max_sessions||serial_==std::numeric_limits<std::uint64_t>::max())return {};
        auto next=std::make_unique<NativeUserSession>();
        auto generation=serial_+1;
        sessions_.emplace(client,Slot{generation,std::move(next)});serial_=generation;
        return Handle{epoch,generation,client};
    }
    NativeUserSession* get(Handle h)noexcept{
        if(!h.epoch||h.epoch!=epoch_)return nullptr;
        auto i=sessions_.find(h.client);
        return i==sessions_.end()||i->second.generation!=h.generation?nullptr:i->second.value.get();
    }
    bool remove(Handle h)noexcept{
        if(!get(h))return false;
        sessions_.erase(h.client);return true;
    }
};
// Legacy metadata; actual issuance and secret storage stay in the native
// token store. New tokens may use a longer representation.
struct NativeApiTokenView {
    static constexpr std::size_t legacy_token_length=32;
    static constexpr std::int64_t default_timeout=std::numeric_limits<std::int64_t>::max();
    std::string_view value;
    std::int64_t expiry=0;
    bool active(std::int64_t now)const noexcept{return TokenExpiry::active(now,expiry);}
};
}
