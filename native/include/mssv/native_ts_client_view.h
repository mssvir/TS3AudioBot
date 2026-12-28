// TS3AudioBot contributors. Licensed under OSL-3.0.
// Bot-facing TS client policy and command construction. The authenticated
// session owner alone submits commands, never this cache or a raw API caller.
#pragma once
#include "mssv/ts_command_builder.h"
#include "mssv/ts_reconnect_schedule.h"
#include "mssv/ts_client_cache.h"
#include <map>
#include <set>
namespace mssv {
struct NativeBotClientEntry {
    std::uint16_t id=0;std::uint64_t channel=0,db_id=0;
    std::string uid,name;
};
class NativeTsClientView {
    std::uint64_t epoch_=0,reconnect_channel_=0;
    std::uint16_t self_=0;
    bool valid_=false,active_=false;
    std::optional<bool> alone_;
    std::map<std::uint16_t,NativeBotClientEntry> clients_;
public:
    bool begin(std::uint64_t epoch,std::uint16_t self){
        if(!epoch||epoch<=epoch_||!self)return false;
        epoch_=epoch;self_=self;active_=true;valid_=false;clients_.clear();alone_.reset();return true;
    }
    void close(std::uint64_t epoch)noexcept{
        if(epoch!=epoch_)return;
        active_=valid_=false;clients_.clear();alone_.reset();
    }
    void invalidate(std::uint64_t epoch)noexcept{if(epoch==epoch_)valid_=false;}
    // Only a complete admitted clientlist can publish a replacement.
    bool refresh(std::uint64_t epoch,std::span<const NativeBotClientEntry> rows){
        if(!active_||epoch!=epoch_||rows.size()>4096)return false;
        std::map<std::uint16_t,NativeBotClientEntry> next;
        for(auto& row:rows){
            if(!row.id||!row.channel||row.uid.size()>128||row.name.size()>512||
               !ts::valid_command_utf8(row.uid)||!ts::valid_command_utf8(row.name)||
               !next.emplace(row.id,row).second)return false;
        }
        if(!next.contains(self_))return false;
        reconnect_channel_=next.at(self_).channel;clients_.swap(next);valid_=true;return true;
    }
    bool accept_text(std::uint64_t epoch,std::uint16_t sender)const noexcept{
        return active_&&epoch==epoch_&&sender&&sender!=self_;
    }
    std::optional<bool> presence_change(std::uint64_t epoch){
        if(!active_||epoch!=epoch_||!valid_)return {};
        auto self=clients_.find(self_);if(self==clients_.end())return {};
        bool alone=std::none_of(clients_.begin(),clients_.end(),[&](const auto& pair){
            return pair.first!=self_&&pair.second.channel==self->second.channel;
        });
        if(alone_==alone)return {};
        alone_=alone;
        return alone;
    }
    const NativeBotClientEntry* find(std::uint64_t epoch,std::uint16_t id)const noexcept{
        if(!valid_||!active_||epoch!=epoch_)return nullptr;
        auto it=clients_.find(id);return it==clients_.end()?nullptr:&it->second;
    }
    const NativeBotClientEntry* exact_name(std::uint64_t epoch,std::string_view name)const noexcept{
        if(!valid_||!active_||epoch!=epoch_)return nullptr;
        const NativeBotClientEntry* result=nullptr;
        for(auto& [id,row]:clients_){(void)id;if(row.name==name){if(result)return nullptr;result=&row;}}
        return result;
    }
    void observe_self_channel(std::uint64_t epoch,std::uint16_t id,std::uint64_t channel)noexcept{
        if(active_&&epoch==epoch_&&id==self_&&channel){reconnect_channel_=channel;valid_=false;}
    }
    std::string default_channel(std::string_view configured)const{
        return reconnect_channel_?"/"+std::to_string(reconnect_channel_):std::string(configured);
    }
    void reset_reconnect_channel()noexcept{reconnect_channel_=0;}
};
namespace native_ts_client_commands {
inline std::optional<std::string> text(std::string_view message,unsigned mode,std::uint64_t target){
    if(mode<1||mode>3||(mode==1&&!target))return {};
    ts::TsCommandBuilder cmd("sendtextmessage");
    if(!cmd.add("targetmode",mode)||!cmd.add("target",target)||!cmd.add("msg",message))return {};
    return cmd.serialize();
}
inline std::optional<std::string> nickname(std::string_view name){
    ts::TsCommandBuilder cmd("clientupdate");if(name.empty()||!cmd.add("client_nickname",name))return {};return cmd.serialize();
}
inline std::optional<std::string> badges(std::string_view value){
    std::string badges(value);
    if(!value.starts_with("overwolf=")&&!value.starts_with("badges="))badges="overwolf=0:badges="+badges;
    ts::TsCommandBuilder cmd("clientupdate");if(!cmd.add("client_badges",badges))return {};return cmd.serialize();
}
inline std::optional<std::string> description(std::uint16_t self,std::string_view value){
    ts::TsCommandBuilder cmd("clientedit");if(!self||!cmd.add("clid",self)||!cmd.add("client_description",value))return {};return cmd.serialize();
}
inline std::optional<std::string> kick(std::span<const std::uint16_t> clients,bool server,std::optional<std::string> reason={}){
    if(clients.empty()||clients.size()>ts::command_row_limit)return {};
    std::set<std::uint16_t> unique;
    for(auto id:clients)if(!id||!unique.insert(id).second)return {};
    ts::TsCommandBuilder cmd("clientkick");
    if(!cmd.add("reasonid",server?5:4)||!cmd.add_multi("clid",clients)||!cmd.add("reasonmsg",reason))return {};
    return cmd.serialize();
}
// Password must already have been normalized by the trusted transport.
inline std::optional<std::string> move(std::uint16_t self,std::uint64_t channel,std::optional<std::string> password={}){
    ts::TsCommandBuilder cmd("clientmove");
    if(!self||!channel||!cmd.add("clid",self)||!cmd.add("cid",channel)||!cmd.add("cpw",password))return {};
    return cmd.serialize();
}
inline std::optional<std::string> client_info(std::uint16_t id){
    ts::TsCommandBuilder cmd("clientinfo");if(!id||!cmd.add("clid",id))return {};return cmd.serialize();
}
inline std::optional<std::string> client_list(){
    ts::TsCommandBuilder cmd("clientlist");if(!cmd.add_option("uid"))return {};return cmd.serialize();
}
}
}
