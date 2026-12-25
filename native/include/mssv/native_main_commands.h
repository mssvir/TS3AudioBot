// TS3AudioBot contributors. Licensed under OSL-3.0.
// Concrete subset of MainCommands; register into a fresh staging registry.
#pragma once
#include "mssv/native_expression_commands.h"
#include "mssv/native_playlist_codec.h"
#include "mssv/native_graph_player.h"
#include "mssv/native_text_util.h"
namespace mssv {
inline bool native_register_main_commands(NativeCommandDispatcher& d,NativePlaylistManager& queue,
    NativeGraphPlayer& player,std::function<std::uint64_t()> now){
    using R=NativeCommandResult;using E=NativeCommandError;
    if(!now||!native_register_expression_commands(d))return false;
    auto noargs=[](auto operation){
        return [operation](NativeCommandContext&,std::span<NativeLazyArgument> args)->R{
            if(!args.empty())return R::failure(E::command_error);return operation();
        };
    };
    if(!d.register_handler(u"print",[](auto&,std::span<NativeLazyArgument> args)->R{
        std::u16string output;
        for(auto& arg:args){
            auto r=native_command_to_string(arg.evaluate());if(!r.ok())return r;
            auto t=r.text();if(!t||t->size()>65536-output.size())return R::failure(E::command_error);output+=*t;
        }return {std::move(output),{}};
    }))return false;
    if(!d.register_handler(u"clear",noargs([&]()->R{queue.clear();return {};})))return false;
    if(!d.register_handler(u"pause",noargs([&player,now]()->R{
        return player.set_paused(!player.paused(),now())?R{}:R::failure(E::command_error);
    })))return false;
    if(!d.register_handler(u"random",noargs([&]()->R{return {queue.random(),{}};})))return false;
    for(auto [path,value]:std::array<std::pair<std::u16string_view,bool>,2>{{{u"random on",true},{u"random off",false}}})
        if(!d.register_handler(path,noargs([&queue,value]()->R{return queue.set_random(value)?R{}:R::failure(E::command_error);})))return false;
    if(!d.register_handler(u"repeat",noargs([&]()->R{return {static_cast<std::int64_t>(queue.loop()),{}};})))return false;
    for(auto [path,mode]:std::array<std::pair<std::u16string_view,PlaylistLoop>,3>{{{u"repeat off",PlaylistLoop::off},{u"repeat one",PlaylistLoop::one},{u"repeat all",PlaylistLoop::all}}})
        if(!d.register_handler(path,noargs([&queue,mode]()->R{queue.set_loop(mode);return {};})))return false;
    if(!d.register_handler(u"seek",[&player,now](auto&,std::span<NativeLazyArgument> args)->R{
        if(args.size()!=1)return R::failure(E::missing_parameter);
        auto r=native_command_to_string(args[0].evaluate());if(!r.ok())return r;
        auto t=r.text();if(!t)return R::failure(E::command_error);
        auto s=native_utf16_to_utf8(*t);auto pos=s?native_parse_time(*s):std::nullopt;
        if(!pos||pos->count()<0)return R::failure(E::command_error);
        auto length=player.length();if(length&&*pos>*length)return R::failure(E::command_error);
        return player.seek(*pos,now())?R{}:R::failure(E::command_error);
    }))return false;
    return true;
}
}
