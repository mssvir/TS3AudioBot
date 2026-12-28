// TS3AudioBot - An advanced Musicbot for Teamspeak 3
// Copyright (C) 2017 TS3AudioBot contributors
// Explicit configuration schema replacing managed reflection of ConfRoot/ConfBot.
// Licensed under the Open Software License v. 3.0.
#pragma once
#include "mssv/native_config_tree.h"
#include <stdexcept>
#include <initializer_list>
namespace mssv {
namespace config_schema_detail {
using Node=NativeConfigNode;
using Validate=std::function<bool(const Node&)>;
inline void field(NativeConfigSchema& s,std::string name,Node value,Validate validate={},bool secret=false,bool array=false){
    if(!s.add(std::move(name),{std::move(value),false,secret,array,std::move(validate),{}}))
        throw std::logic_error("invalid native config schema");
}
inline void str(NativeConfigSchema& s,std::string name,std::string value={},bool secret=false,Validate v={}){
    field(s,std::move(name),Node{std::move(value)},std::move(v),secret);
}
inline void flag(NativeConfigSchema& s,std::string name,bool value){
    field(s,std::move(name),Node{value});
}
inline void integer(NativeConfigSchema& s,std::string name,std::int64_t value,std::int64_t min,std::int64_t max){
    field(s,std::move(name),Node{value},[=](const Node& n){auto p=std::get_if<std::int64_t>(&n.value);return p&&*p>=min&&*p<=max;});
}
inline void decimal(NativeConfigSchema& s,std::string name,double value,double min,double max){
    field(s,std::move(name),Node{value},[=](const Node& n){auto p=std::get_if<double>(&n.value);return p&&*p>=min&&*p<=max;});
}
inline Validate choices(std::initializer_list<std::string_view> values){
    std::vector<std::string> list;
    for(auto x:values)list.emplace_back(x);
    return [list=std::move(list)](const Node& n){
        auto p=std::get_if<std::string>(&n.value);if(!p)return false;
        auto lower=[](std::string x){for(auto& c:x)if(c>='A'&&c<='Z')c=static_cast<char>(c+32);return x;};
        auto value=lower(*p);
        return std::any_of(list.begin(),list.end(),[&](const auto& x){return lower(x)==value;});
    };
}
inline void strings(NativeConfigSchema& s,std::string name,std::initializer_list<std::string_view> values){
    Node::Array a;for(auto x:values)a.push_back(Node{std::string(x)});
    field(s,std::move(name),Node{std::move(a)},[](const Node& n){
        auto a=n.array();return a&&std::all_of(a->begin(),a->end(),[](const Node& x){return std::holds_alternative<std::string>(x.value);});
    },false,true);
}
inline void password(NativeConfigSchema& s,const std::string& p){
    str(s,p+".pw","",true);flag(s,p+".hashed",false);flag(s,p+".autohash",false);
}
inline void bot(NativeConfigSchema& s,const std::string& p){
    auto key=[&](std::string_view n){return p+std::string(n);};
    integer(s,key("bot_group_id"),0,0,INT64_MAX);
    flag(s,key("generate_status_avatar"),true);flag(s,key("set_status_description"),true);
    str(s,key("language"),"en");flag(s,key("run"),false);
    str(s,key("commands.matcher"),"ic3",false,choices({"ic3","exact","substring","hamming"}));
    str(s,key("commands.long_message"),"Split",false,choices({"split","drop"}));
    integer(s,key("commands.long_message_split_limit"),1,0,INT32_MAX);
    flag(s,key("commands.color"),true);integer(s,key("commands.command_complexity"),64,1,INT32_MAX);
    field(s,key("commands.alias"),Node{Node::Table{}},[](const Node& n){
        auto t=n.table();return t&&std::all_of(t->begin(),t->end(),[](const auto& x){return std::holds_alternative<std::string>(x.second.value);});
    });
    str(s,key("connect.address"));str(s,key("connect.channel"));str(s,key("connect.badges"));str(s,key("connect.name"),"TS3AudioBot");
    password(s,key("connect.server_password"));password(s,key("connect.channel_password"));
    str(s,key("connect.client_version.build"));str(s,key("connect.client_version.platform"));str(s,key("connect.client_version.sign"));
    str(s,key("connect.identity.key"),"",true);integer(s,key("connect.identity.offset"),0,0,INT64_MAX);
    integer(s,key("connect.identity.level"),-1,-1,INT32_MAX);
    strings(s,key("reconnect.ontimeout"),{"1s","2s","5s","10s","30s","1m","5m","repeat last"});
    strings(s,key("reconnect.onkick"),{});strings(s,key("reconnect.onban"),{});
    strings(s,key("reconnect.onerror"),{"30s","repeat last"});strings(s,key("reconnect.onshutdown"),{"5m"});
    decimal(s,key("audio.volume.default"),50,0,100);decimal(s,key("audio.volume.min"),25,0,100);
    decimal(s,key("audio.volume.max"),75,0,100);decimal(s,key("audio.max_user_volume"),100,0,100);
    integer(s,key("audio.bitrate"),48,1,INT32_MAX);str(s,key("audio.send_mode"),"voice");
    flag(s,key("history.enabled"),true);flag(s,key("history.fill_deleted_ids"),true);
    for(auto name:{"onconnect","ondisconnect","onidle","onalone","onparty","onsongstart"})str(s,key(std::string("events.")+name));
    for(auto name:{"idletime","alone_delay","party_delay"})str(s,key(std::string("events.")+name),"0s");
}
}
[[nodiscard]] inline NativeConfigSchema native_bot_schema(){
    NativeConfigSchema s;config_schema_detail::bot(s,"");return s;
}
[[nodiscard]] inline NativeConfigSchema native_root_schema(){
    using namespace config_schema_detail;
    NativeConfigSchema s;bot(s,"bot.");
    str(s,"configs.bots_path","bots");flag(s,"configs.send_stats",true);
    str(s,"db.path","ts3audiobot.db");str(s,"factories.media.path");
    str(s,"factories.youtube.prefer_resolver","Internal",false,choices({"internal","youtubedl"}));
    str(s,"factories.youtube.youtube_api_key","",true);str(s,"factories.youtube.cookie_file","",true);
    str(s,"factories.youtube.extractor_args","",true);
    str(s,"factories.youtube.playback_mode","HlsStreaming",false,choices({"hlsstreaming","directdownload","auto"}));
    str(s,"factories.youtube.hls_options","",true);str(s,"tools.youtube-dl.path");str(s,"tools.ffmpeg.path","ffmpeg");
    str(s,"rights.path","rights.toml");str(s,"plugins.path","plugins");
    strings(s,"web.hosts",{"*"});integer(s,"web.port",58913,1,65535);
    flag(s,"web.api.enabled",true);integer(s,"web.api.command_complexity",64,1,INT32_MAX);
    str(s,"web.api.matcher","exact",false,choices({"exact","substring","ic3","hamming"}));
    flag(s,"web.interface.enabled",true);str(s,"web.interface.path");
    return s;
}
} // namespace mssv
