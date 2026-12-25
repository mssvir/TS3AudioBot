// TS3AudioBot contributors. Licensed under OSL-3.0.
// Serialized bot event policy. No timers, threads or transport side effects
// outside the existing owner; all delayed actions are generation scoped.
#pragma once
#include "mssv/native_call_models.h"
#include <limits>
#include <array>
namespace mssv {
struct NativeBotScripts {
    ResourceText connect,disconnect,idle,alone,party,song_start;
    std::uint64_t idle_ms=0,alone_ms=0,party_ms=0;
};
class NativeBotEvents {
public:
    enum class Kind{connect,disconnect,idle,alone,party,song_start};
    struct Action{Kind kind;ResourceText script;std::uint64_t epoch;};
private:
    NativeBotScripts scripts_;
    std::uint64_t epoch_=0,last_=0;
    bool connected_=false,playing_=false,closed_=false,quiz_=false;
    std::optional<bool> alone_;
    std::optional<std::uint64_t> idle_,presence_;
    std::optional<std::uint64_t> deadline(std::uint64_t now,std::uint64_t delay)const noexcept{
        if(delay>std::numeric_limits<std::uint64_t>::max()-now)return {};return now+delay;
    }
    bool observe(std::uint64_t now)noexcept{if(now<last_)return false;last_=now;return true;}
    void schedule_idle(std::uint64_t now){
        idle_.reset();if(connected_&&!playing_&&!scripts_.idle.empty()&&scripts_.idle_ms)idle_=deadline(now,scripts_.idle_ms);
    }
    std::optional<Action> action(Kind kind,const ResourceText& script)const{
        if(script.empty())return {};return Action{kind,script,epoch_};
    }
public:
    explicit NativeBotEvents(NativeBotScripts scripts):scripts_(std::move(scripts)){}
    bool current(const Action& action)const noexcept{return !closed_&&action.epoch==epoch_;}
    std::optional<Action> connected(std::uint64_t epoch,std::uint64_t now){
        if(closed_||!epoch||epoch<=epoch_||!observe(now))return {};
        epoch_=epoch;connected_=true;playing_=false;alone_.reset();presence_.reset();schedule_idle(now);
        return action(Kind::connect,scripts_.connect);
    }
    std::optional<Action> disconnected(std::uint64_t epoch,std::uint64_t now){
        if(closed_||!connected_||epoch!=epoch_||!observe(now))return {};
        connected_=false;idle_.reset();presence_.reset();playing_=false;alone_.reset();
        return action(Kind::disconnect,scripts_.disconnect);
    }
    void close()noexcept{closed_=true;connected_=false;idle_.reset();presence_.reset();}
    bool before_song(std::uint64_t epoch,std::uint64_t now){
        if(closed_||!connected_||epoch!=epoch_||!observe(now))return false;
        idle_.reset();return true;
    }
    std::optional<Action> song_started(std::uint64_t epoch,std::uint64_t now){
        if(!before_song(epoch,now))return {};playing_=true;return action(Kind::song_start,scripts_.song_start);
    }
    bool playback_stopped(std::uint64_t epoch,std::uint64_t now){
        if(closed_||!connected_||epoch!=epoch_||!observe(now))return false;
        playing_=false;schedule_idle(now);return true;
    }
    bool presence_changed(std::uint64_t epoch,bool alone,std::uint64_t now){
        if(closed_||!connected_||epoch!=epoch_||!observe(now))return false;
        if(alone_==alone)return true;
        alone_=alone;presence_.reset();
        auto& script=alone?scripts_.alone:scripts_.party;
        if(!script.empty())presence_=deadline(now,alone?scripts_.alone_ms:scripts_.party_ms);
        return true;
    }
    std::vector<Action> poll(std::uint64_t now){
        std::vector<Action> result;if(closed_||!connected_||!observe(now))return result;
        if(presence_&&now>=*presence_){presence_.reset();if(alone_){
            auto a=*alone_?action(Kind::alone,scripts_.alone):action(Kind::party,scripts_.party);if(a)result.push_back(std::move(*a));}}
        if(idle_&&now>=*idle_){schedule_idle(now);if(auto a=action(Kind::idle,scripts_.idle))result.push_back(std::move(*a));}
        return result;
    }
    std::optional<std::uint64_t> next_deadline()const noexcept{
        if(idle_&&presence_)return std::min(*idle_,*presence_);return idle_?idle_:presence_;
    }
    bool quiz()const noexcept{return quiz_;}
    void set_quiz(bool value)noexcept{quiz_=value;}
    ResourceText description(const NativePlayInfoEvent* current,std::u16string_view sleeping,std::u16string_view quiz)const{
        if(!playing_)return ResourceText(sleeping);
        if(quiz_)return ResourceText(quiz);
        return current&&current->resource_data().title?*current->resource_data().title:ResourceText{};
    }
    static std::optional<std::u16string_view> user_command(std::u16string_view message)noexcept{
        while(message.starts_with(u" "))message.remove_prefix(1);
        if(message.empty()||message.size()>16384||message.front()!=u'!')return {};return message;
    }
};
}
