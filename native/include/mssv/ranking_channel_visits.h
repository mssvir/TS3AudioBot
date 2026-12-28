// KBTS3AudioBot contributors. Licensed under OSL-3.0.
// Channel visits and marking proposals. Does not delete, edit, move clients,
// or send reports. The owner must use an authenticated complete snapshot and
// authorize each proposal against current occupancy and configured scope.
#pragma once
#include "mssv/ranking_policy.h"
namespace mssv::ranking {
struct VisitChannel {
    ChannelId id,parent;
    std::string name,description;
    bool occupied=false;
};
struct MarkedChannel {
    ChannelId id;
    std::string name,description,topic;
};
class ChannelVisits {
    std::map<ChannelId,std::uint32_t> visits_;
    std::set<ChannelId> ignored_;
    static constexpr std::size_t max_channels=16000;
    static constexpr std::string_view warning="[size=40][color=red]This channel is marked for deletion![/color][/size]\n\n"
        "[size=15][color=green]Channels without activity for several months are marked for deletion and will be removed soon.[/color][/size]\n"
        "[size=12][color=yellow]If this is your channel and you believe this is a mistake, please contact one of the admins or moderators.\n\nHappy gaming![/color][/size]";
    static bool valid_channels(std::span<const VisitChannel> channels) {
        if(channels.size()>max_channels)return false;
        std::set<ChannelId> ids;
        for(const auto& c:channels) {
            if(!c.id.value||c.id==c.parent||!ids.insert(c.id).second||
               c.name.empty()||c.name.size()>512||c.description.size()>8192||
               !native_utf8_to_utf16(c.name)||!native_utf8_to_utf16(c.description))return false;
        }
        return true;
    }
public:
    std::uint32_t count(ChannelId id)const {
        auto i=visits_.find(id);
        return i==visits_.end()?0:i->second;
    }
    bool load(std::string_view visit_json,std::string_view ignore_json) {
        auto v=NativeJsonParser::parse(visit_json);
        auto i=NativeJsonParser::parse(ignore_json);
        if(!v||!i)return false;
        auto object=std::get_if<NativeJson::Object>(&v->value);
        auto array=std::get_if<NativeJson::Array>(&i->value);
        if(!object||!array||object->size()>max_channels||array->size()>max_channels)return false;
        ChannelVisits staged;
        for(const auto& [key,value]:*object) {
            auto id=ChannelId::parse(key);
            auto count=std::get_if<std::int64_t>(&value.value);
            if(!id||!id->value||!count||*count<0||
               *count>std::numeric_limits<std::int32_t>::max()||
               !staged.visits_.emplace(*id,static_cast<std::uint32_t>(*count)).second)return false;
        }
        for(const auto& value:*array) {
            auto id=ChannelId::from_json(value);
            if(!id||!id->value||!staged.ignored_.insert(*id).second)return false;
        }
        *this=std::move(staged);
        return true;
    }
    std::optional<std::string> save_visits()const {
        NativeJson::Object out;
        for(const auto& [id,count]:visits_)out.emplace(id.text(),NativeJson{static_cast<std::uint64_t>(count)});
        return NativeJsonWriter::serialize(NativeJson{std::move(out)});
    }
    std::optional<std::string> save_ignored()const {
        NativeJson::Array out;
        for(auto id:ignored_)out.push_back(id.json());
        return NativeJsonWriter::serialize(NativeJson{std::move(out)});
    }
    bool record(ChannelId target) {
        if(!target.value)return false;
        auto i=visits_.find(target);
        if(i==visits_.end()) {
            if(visits_.size()>=max_channels)return false;
            visits_.emplace(target,1);
        } else {
            if(i->second>=static_cast<std::uint32_t>(std::numeric_limits<std::int32_t>::max()))return false;
            ++i->second;
        }
        return true;
    }
    bool add_ignore(ChannelId id) {
        if(!id.value)return false;
        if(ignored_.contains(id))return true;
        if(ignored_.size()>=max_channels)return false;
        return ignored_.insert(id).second;
    }
    bool remove_ignore(ChannelId id){return ignored_.erase(id)!=0;}
    bool protected_channel(const VisitChannel& c,ChannelId parent)const {
        return c.id==parent||c.parent==parent||ignored_.contains(c.id);
    }
    // Existing managed code protects children but could rename the parent
    // itself. Native also protects the parent, occupied channels and already
    // marked channels; a missing visit count is never proof of inactivity.
    // Owner explicitly admits a completed observation period and date.
    std::optional<std::vector<MarkedChannel>> mark_candidates(
        std::span<const VisitChannel> channels,ChannelId protected_parent,
        std::string_view deletion_date,bool observation_complete)const {
        if(!observation_complete||!protected_parent.value||!valid_channels(channels)||
           deletion_date.size()!=10)return {};
        for(std::size_t i=0;i<deletion_date.size();++i) {
            if(i==2||i==5){if(deletion_date[i]!='-')return {};}
            else if(deletion_date[i]<'0'||deletion_date[i]>'9')return {};
        }
        auto suffix=native_utf8_to_utf16(" - delete "+std::string(deletion_date));
        if(!suffix||suffix->size()>=40)return {};
        std::vector<MarkedChannel> out;
        for(const auto& c:channels) {
            if(protected_channel(c,protected_parent)||c.occupied||count(c.id)||
               c.description.starts_with(warning)||c.name.find(" - delete ")!=std::string::npos)continue;
            auto name=native_utf8_to_utf16(c.name);
            if(!name)return {};
            if(name->size()>40-suffix->size()) {
                name->resize(40-suffix->size());
                if(!name->empty()&&name->back()>=0xd800&&name->back()<=0xdbff)name->pop_back();
            }
            *name+=*suffix;
            auto encoded=native_utf16_to_utf8(*name);
            if(!encoded||warning.size()+c.description.size()>8192)return {};
            out.push_back({c.id,std::move(*encoded),std::string(warning)+c.description,"This channel is marked for deletion!"});
        }
        return out;
    }
    std::optional<std::vector<std::string>> report(std::span<const VisitChannel> channels,
        ChannelId parent,std::size_t max_page=8000)const {
        if(!parent.value||!valid_channels(channels)||max_page<64||max_page>8000)return {};
        if(channels.empty())return std::vector<std::string>{"No channels found."};
        std::vector<std::string> pages;
        std::string page="Channel Visits:\n";
        for(const auto& c:channels) {
            std::string line="[color=green]"+c.name+"[/color] : [color=red]"+
                std::to_string(count(c.id))+" visits[/color]";
            if(protected_channel(c,parent))line+=" [color=yellow](Ignored)[/color]";
            line+='\n';
            if(line.size()>max_page)return {};
            if(page.size()+line.size()>max_page){pages.push_back(std::move(page));page.clear();}
            page+=line;
        }
        if(!page.empty())pages.push_back(std::move(page));
        return pages;
    }
};
} // namespace mssv::ranking
