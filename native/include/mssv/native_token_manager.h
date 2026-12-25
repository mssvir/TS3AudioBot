// TS3AudioBot contributors. Licensed under OSL-3.0.
// Native TokenManager facade; reuses the durable single-owner store.
#pragma once
#include "mssv/native_token_store.h"
#include "mssv/native_utc_ticks.h"
#include <cstring>
#include <limits>
#include <optional>
#include <string>
namespace mssv {
template<std::size_t Capacity=128> class NativeTokenManager {
    using Store=ts::NativeTokenStore<Capacity>;
    Store store_;
public:
    using Result=typename Store::Result;
    struct IssueResult{Result status;std::optional<std::string> credential;};
    [[nodiscard]] bool open(int directory_fd)noexcept{return store_.open_store(directory_fd);}
    void close()noexcept{store_.close_store();}
    [[nodiscard]] bool ready()const noexcept{return store_.ready();}
    [[nodiscard]] std::optional<std::string_view> active(std::string_view uid)const noexcept{
        auto now=utc_now_ticks();return now?store_.active(uid,*now):std::nullopt;
    }
    // Call only after explicit authorization. The returned UID:token is
    // sensitive, must not be logged, and must be cleared by its consumer.
    // Allocate before the durable mutation; never expose an uncommitted token.
    [[nodiscard]] IssueResult issue(std::string_view uid,std::optional<std::int64_t> timeout={}){
        if(!ts::api_auth_detail::valid_credential(uid,128)||uid.find(':')!=uid.npos)return {Result::rejected,{}};
        auto now=utc_now_ticks();if(!now)return {Result::unavailable,{}};
        auto expiry=TokenExpiry::add(*now,timeout.value_or(std::numeric_limits<std::int64_t>::max()));
        if(!expiry)return {Result::rejected,{}};
        typename Store::Issued issued{};
        struct Wipe{typename Store::Issued& v;~Wipe(){OPENSSL_cleanse(v.data(),v.size());}} wipe{issued};
        std::string credential(uid);credential.push_back(':');credential.resize(uid.size()+1+issued.size());
        const auto status=store_.rotate(std::string_view(credential.data(),uid.size()),*expiry,issued);
        if(status!=Result::committed)return {status,{}};
        std::memcpy(credential.data()+uid.size()+1,issued.data(),issued.size());
        return {status,std::move(credential)};
    }
    [[nodiscard]] Result revoke(std::string_view uid)noexcept{return store_.revoke(uid);}
    // No implicit deletion on authentication lookup: expired credentials
    // are denied by the store. A separately authorized maintenance owner
    // may revoke expired records. Native storage uses 64 hex characters.
    static std::optional<std::string_view> lookup(void* self,std::string_view uid)noexcept{
        return self?static_cast<NativeTokenManager*>(self)->active(uid):std::nullopt;
    }
};
} // namespace mssv
