// KBTS3AudioBot contributors. Licensed under OSL-3.0.
// Native document repository. Single owner only; never opens or converts
// the historical LiteDB file. ObjectId values use 24 lower-case hex digits.
#pragma once
#include "mssv/ranking_interfaces.h"
#include "mssv/native_db_store.h"
#include <openssl/rand.h>
namespace mssv::ranking {
namespace user_detail {
inline bool id_valid(std::string_view s)noexcept{
    if(s.size()!=24)return false;
    for(char c:s)if(!((c>='0'&&c<='9')||(c>='a'&&c<='f')))return false;
    return true;
}
inline std::optional<std::string> object_id(){
    std::array<unsigned char,12> random{};if(RAND_bytes(random.data(),random.size())!=1)return {};
    constexpr std::string_view digits="0123456789abcdef";std::string id;
    for(auto byte:random){id+=digits[byte>>4];id+=digits[byte&15];}return id;
}
inline bool valid(const TSUser& u){
    if(!id_valid(u.Id)||!u.UserID.valid()||u.UserID.value=="anonymous"||u.UserID.value=="serveradmin"||
        !std::isfinite(u.Score)||u.Score<0||u.SetupStep<0||u.OnlineTime<0)return false;
    for(auto time:{u.SetupDate,u.LastUpdate,u.LastNotification})if(time<0||time>3155378975999999999LL)return false;
    for(auto text:{std::string_view(u.Name),std::string_view(u.Nickname),std::string_view(u.SteamID),std::string_view(u.CountryCode)})
        if(text.size()>4096||!native_utf8_to_utf16(text))return false;
    return true;
}
template<class T>bool read(const NativeJson* j,T& out){
    if(!j)return false;
    if constexpr(std::is_same_v<T,std::string>||std::is_same_v<T,bool>){
        auto p=std::get_if<T>(&j->value);if(!p)return false;out=*p;return true;
    }else if constexpr(std::is_same_v<T,ts::catalog::Uid>){
        auto p=ts::catalog::Uid::from_json(*j);if(!p)return false;out=std::move(*p);return true;
    }else if constexpr(std::is_same_v<T,ts::catalog::ClientId>||std::is_same_v<T,ts::catalog::ChannelId>){
        auto p=T::from_json(*j);if(!p)return false;out=*p;return true;
    }else if constexpr(std::is_same_v<T,float>){
        double v;if(auto p=std::get_if<double>(&j->value))v=*p;else if(auto p=std::get_if<std::int64_t>(&j->value))v=*p;
        else if(auto p=std::get_if<std::uint64_t>(&j->value))v=*p;else return false;
        if(!std::isfinite(v)||v>std::numeric_limits<float>::max()||v<-std::numeric_limits<float>::max())return false;
        out=static_cast<float>(v);return true;
    }else if constexpr(std::is_integral_v<T>){
        if(auto p=std::get_if<std::int64_t>(&j->value)){
            if(!std::in_range<T>(*p))return false;
            out=static_cast<T>(*p);
            return true;
        }
        if(auto p=std::get_if<std::uint64_t>(&j->value)){
            if(!std::in_range<T>(*p))return false;
            out=static_cast<T>(*p);
            return true;
        }
        return false;
    }
    return false;
}
inline std::optional<NativeJson> encode(const TSUser& u){
    if(!valid(u))return {};
    return NativeJson{NativeJson::Object{
        {"Id",NativeJson{u.Id}},
        {"UserID",u.UserID.json()},
        {"ClientID",u.ClientID.json()},
        {"Name",NativeJson{u.Name}},
        {"Score",NativeJson{static_cast<double>(u.Score)}},
        {"Nickname",NativeJson{u.Nickname}},
        {"SetupDone",NativeJson{u.SetupDone}},
        {"SkipSetup",NativeJson{u.SkipSetup}},
        {"AcceptedRules",NativeJson{u.AcceptedRules}},
        {"SetupStep",NativeJson{static_cast<std::int64_t>(u.SetupStep)}},
        {"WantsOwnChannel",NativeJson{u.WantsOwnChannel}},
        {"WantsOwnChannelNotificationSend",NativeJson{u.WantsOwnChannelNotificationSend}},
        {"SetupDate",NativeJson{u.SetupDate}},
        {"LastUpdate",NativeJson{u.LastUpdate}},
        {"LastNotification",NativeJson{u.LastNotification}},
        {"SteamID",NativeJson{u.SteamID}},
        {"NotificationSend",NativeJson{u.NotificationSend}},
        {"DailyStatusEnabled",NativeJson{u.DailyStatusEnabled}},
        {"CountryCode",NativeJson{u.CountryCode}},
        {"RankingEnabled",NativeJson{u.RankingEnabled}},
        {"ChannelID",u.ChannelID.json()},
        {"ChannelIDInt",NativeJson{u.ChannelIDInt}},
        {"isOnline",NativeJson{u.isOnline}},
        {"OnlineTime",NativeJson{u.OnlineTime}},
    }};
}
inline std::optional<TSUser> decode(const NativeJson& j){
    TSUser u;
    if(!read(j.member("Id"),u.Id))return {};
    if(!read(j.member("UserID"),u.UserID))return {};
    if(!read(j.member("ClientID"),u.ClientID))return {};
    if(!read(j.member("Name"),u.Name))return {};
    if(!read(j.member("Score"),u.Score))return {};
    if(!read(j.member("Nickname"),u.Nickname))return {};
    if(!read(j.member("SetupDone"),u.SetupDone))return {};
    if(!read(j.member("SkipSetup"),u.SkipSetup))return {};
    if(!read(j.member("AcceptedRules"),u.AcceptedRules))return {};
    if(!read(j.member("SetupStep"),u.SetupStep))return {};
    if(!read(j.member("WantsOwnChannel"),u.WantsOwnChannel))return {};
    if(!read(j.member("WantsOwnChannelNotificationSend"),u.WantsOwnChannelNotificationSend))return {};
    if(!read(j.member("SetupDate"),u.SetupDate))return {};
    if(!read(j.member("LastUpdate"),u.LastUpdate))return {};
    if(!read(j.member("LastNotification"),u.LastNotification))return {};
    if(!read(j.member("SteamID"),u.SteamID))return {};
    if(!read(j.member("NotificationSend"),u.NotificationSend))return {};
    if(!read(j.member("DailyStatusEnabled"),u.DailyStatusEnabled))return {};
    if(!read(j.member("CountryCode"),u.CountryCode))return {};
    if(!read(j.member("RankingEnabled"),u.RankingEnabled))return {};
    if(!read(j.member("ChannelID"),u.ChannelID))return {};
    if(!read(j.member("ChannelIDInt"),u.ChannelIDInt))return {};
    if(!read(j.member("isOnline"),u.isOnline))return {};
    if(!read(j.member("OnlineTime"),u.OnlineTime))return {};
    if(!valid(u))return {};
    return u;
}
}
class NativeUserRepository:public IUserRepository{
    NativeDbStore& db_;
    static constexpr std::string_view collection="tsusers";
    NativeConfigIo save(TSUser& user,bool insert_only,bool update_only){
        if(!db_.ready())return NativeConfigIo::invalid;
        auto staged=user;
        if(staged.Id.empty()){
            if(update_only)return NativeConfigIo::missing;
            auto id=user_detail::object_id();if(!id)return NativeConfigIo::io_error;staged.Id=std::move(*id);
        }
        bool exists=db_.find(collection,staged.Id)!=nullptr;
        if(insert_only&&exists)return NativeConfigIo::exists;
        if(update_only&&!exists)return NativeConfigIo::missing;
        auto row=user_detail::encode(staged);if(!row)return NativeConfigIo::invalid;
        auto all=get_all();if(!all)return NativeConfigIo::invalid;
        for(auto& u:*all)if(u.UserID==staged.UserID&&u.Id!=staged.Id)return NativeConfigIo::exists;
        auto result=db_.upsert(collection,staged.Id,std::move(*row));
        if(result==NativeConfigIo::ok)user=std::move(staged);
        return result;
    }
public:
    explicit NativeUserRepository(NativeDbStore& db):db_(db){}
    [[nodiscard]] std::optional<std::uint64_t> revision()const noexcept{return db_.revision();}
    // Existing identities only; one revision covers the entire read/modify/
    // commit sequence. No caller-supplied changes to the immutable UID/ID.
    [[nodiscard]] NativeConfigIo update_atomic(std::uint64_t expected,std::span<const TSUser> users){
        if(!db_.revision()||*db_.revision()!=expected||users.empty()||users.size()>256)return NativeConfigIo::invalid;
        std::vector<NativeDbStore::Mutation> changes;changes.reserve(users.size());
        for(const auto& u:users){
            auto previous=find_by_id(u.Id);
            if(!previous)return NativeConfigIo::missing;
            if(previous->UserID!=u.UserID)return NativeConfigIo::invalid;
            auto row=user_detail::encode(u);if(!row)return NativeConfigIo::invalid;
            changes.push_back({std::string(collection),u.Id,std::move(row),true});
        }
        return db_.commit(expected,changes);
    }
    std::optional<TSUser> find_by_id(std::string_view id)override{
        auto row=db_.find(collection,id);if(!row)return {};auto u=user_detail::decode(*row);
        if(!u||u->Id!=id)return {};
        return u;
    }
    std::optional<std::vector<TSUser>> get_all()override{
        auto rows=db_.rows(collection);if(!rows)return {};
        std::vector<TSUser> result;result.reserve(rows->size());
        for(auto& [id,row]:*rows){auto u=user_detail::decode(row);if(!u||u->Id!=id)return {};result.push_back(std::move(*u));}return result;
    }
    std::optional<TSUser> find_one_by_predicate(const Predicate& predicate)override{
        if(!predicate)return {};
        auto all=get_all();
        if(!all)return {};
        for(auto& u:*all)if(predicate(u))return std::move(u);
        return {};
    }
    std::optional<TSUser> find_one(const ts::catalog::Uid& uid)override{
        return find_one_by_predicate([&](auto& u){return u.UserID==uid;});
    }
    std::optional<TSUser> find_one_by_name(std::string_view name)override{
        return find_one_by_predicate([&](auto& u){return u.Name==name;});
    }
    NativeConfigIo insert(TSUser& user)override{return save(user,true,false);}
    NativeConfigIo upsert(TSUser& user)override{return save(user,false,false);}
    NativeConfigIo update(const TSUser& user)override{auto copy=user;return save(copy,false,true);}
};
// Both historical repositories were LiteDB-backed, despite Mock's name.
// Native callers may choose a dedicated store for a mock fixture.
using NativeMockUserRepository=NativeUserRepository;
}
