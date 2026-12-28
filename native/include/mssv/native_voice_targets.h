// TS3AudioBot contributors. Licensed under OSL-3.0.
#pragma once
#include "mssv/native_audio_pipes.h"
#include "mssv/ts_playback_voice_sink.h"
#include <map>
#include <set>
#include <variant>

namespace mssv::audio {
using VoiceDestination=std::variant<ts::ChannelVoiceDestination,ts::WhisperDestination,ts::GroupWhisperDestination>;
// Serialized per-bot target owner. Temporary channels follow IVoiceTarget's
// documented contract rather than CustomTargetPipe's inverted bool bug.
// Snapshot only on control changes; never mutate a destination held by a
// PlaybackVoiceSink. The connection owner must detach and rebind on change.
class VoiceTargets {
    std::map<std::uint64_t,bool> channels_; // true = temporary
    std::set<std::uint16_t> clients_;
    TargetSendMode mode_=TargetSendMode::voice;
    ts::GroupWhisperDestination group_{};
    bool alone_=false;
public:
    TargetSendMode mode()const noexcept{return mode_;}
    void set_mode(TargetSendMode mode)noexcept{mode_=mode;}
    void set_alone(bool alone)noexcept{alone_=alone;}
    bool alone()const noexcept{return alone_;}
    ts::GroupWhisperDestination group()const noexcept{return group_;}
    bool set_group(ts::WhisperGroupType type,ts::WhisperGroupTarget target,std::uint64_t id=0)noexcept{
        if(static_cast<unsigned>(type)>3||static_cast<unsigned>(target)>6)return false;
        group_={type,target,id};return true;
    }
    const auto& channels()const noexcept{return channels_;}
    const auto& clients()const noexcept{return clients_;}
    bool subscribe_channels(bool temporary,std::span<const std::uint64_t> ids){
        auto next=channels_;
        for(auto id:ids){
            if(!id)return false;
            auto [i,added]=next.emplace(id,temporary);
            if(!added)i->second=i->second&&temporary;
            if(next.size()>255)return false;
        }
        channels_.swap(next);return true;
    }
    void unsubscribe_channels(bool temporary,std::span<const std::uint64_t> ids)noexcept{
        for(auto id:ids){auto i=channels_.find(id);if(i!=channels_.end()&&(!temporary||i->second))channels_.erase(i);}
    }
    void clear_temporary()noexcept{
        for(auto i=channels_.begin();i!=channels_.end();)if(i->second)i=channels_.erase(i);else ++i;
    }
    bool subscribe_clients(std::span<const std::uint16_t> ids){
        auto next=clients_;
        for(auto id:ids){if(!id)return false;next.insert(id);if(next.size()>255)return false;}
        clients_.swap(next);return true;
    }
    void unsubscribe_clients(std::span<const std::uint16_t> ids)noexcept{
        for(auto id:ids)clients_.erase(id);
    }
    bool active()const noexcept{
        switch(mode_){
        case TargetSendMode::none:return false;
        case TargetSendMode::voice:return !alone_;
        case TargetSendMode::whisper:return !channels_.empty()||!clients_.empty();
        case TargetSendMode::whisper_group:return true;
        }
        return false;
    }
    // This selection is not authorization; caller supplies channel/group
    // rights and checks connection epoch before attaching a sink.
    std::optional<VoiceDestination> destination()const{
        if(!active())return {};
        switch(mode_){
        case TargetSendMode::none:return {};
        case TargetSendMode::voice:return VoiceDestination{ts::ChannelVoiceDestination{}};
        case TargetSendMode::whisper:{
            std::vector<std::uint64_t> c;c.reserve(channels_.size());
            for(auto& [id,temp]:channels_)c.push_back(id);
            std::vector<std::uint16_t> u(clients_.begin(),clients_.end());
            auto dest=ts::WhisperDestination::copy(c,u);if(!dest)return {};
            return VoiceDestination{std::move(*dest)};
        }
        case TargetSendMode::whisper_group:return VoiceDestination{group_};
        }
        return {};
    }
};
}
