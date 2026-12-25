// KBTS3AudioBot contributors. Licensed under OSL-3.0.
// AutoChannel policy, serialized by an authenticated session owner. Plans
// are not authority to execute; revalidate epoch, occupancy, scope and rights.
#pragma once
#include "mssv/ranking_policy.h"
namespace mssv::ranking {
struct AutoChannelRow {
    ChannelId id,parent;
    std::string name;
    unsigned capacity=0,occupancy=0;
    bool permanent=false;
};
enum class AutoChannelKind { create_parent,create_child,remove_empty };
struct AutoChannelAction {
    AutoChannelKind kind;
    ChannelId parent,target;
    std::string name,topic;
    unsigned capacity;
};
class AutoChannelPolicy {
    static constexpr std::array<std::string_view,35> words{
        "ALPHA","BRAVO","CHARLIE","DELTA","ECHO","FOXTROT","GOLF","HOTEL","INDIA","HERO",
        "CLAN","DUEL","RUN","HP","XP","DPS","GUNS","LIMA","BLIZ","TANGO","RACE","TEAM","WAR",
        "ZONE","RELOAD","GUN","CHARGE","MED","SQUAD","INFANTRY","ARENA","FORT","BATTALION","COMPANY","WIN"};
    static std::string parent_name(unsigned n) {
        return "▪ ■ ┐ ("+std::to_string(n)+") Player-Channels ▪ ↓";
    }
    static std::string child_prefix(unsigned n) {
        return "│→ ("+std::to_string(n)+") Players-";
    }
public:
    // The operator must explicitly select an owned root and maintain a
    // complete list of plugin-created IDs. Name alone never grants deletion.
    static std::optional<std::vector<AutoChannelAction>> plan(ChannelId root,
        std::span<const AutoChannelRow> rows,const std::set<ChannelId>& owned,
        bool create_missing_parents,std::size_t rotation=0) {
        if(!root.value||rows.size()>16000||owned.size()>16000)return {};
        std::map<ChannelId,const AutoChannelRow*> by_id;
        std::set<std::string,std::less<>> names;
        std::set<ChannelId> has_children;
        for(const auto& row:rows) {
            if(!row.id.value||row.id==row.parent||row.name.empty()||row.name.size()>512||
               !native_utf8_to_utf16(row.name)||!by_id.emplace(row.id,&row).second)return {};
            names.insert(row.name);
            if(row.parent.value)has_children.insert(row.parent);
        }
        if(!by_id.contains(root))return {};
        // Validate that every chain terminates at the server root, never a cycle.
        // Bound depth rather than permitting a corrupt tree to cause unbounded work.
        for(const auto& row:rows) {
            auto next=row.parent;
            unsigned depth=0;
            while(next.value) {
                if(++depth>64||next==row.id)return {};
                auto p=by_id.find(next);
                if(p==by_id.end())return {};
                next=p->second->parent;
            }
        }
        std::array<ChannelId,9> parents{};
        for(const auto& row:rows) {
            if(row.parent!=root)continue;
            for(unsigned n=2;n<=8;++n) {
                if(row.name!=parent_name(n))continue;
                if(parents[n].value||!row.permanent||row.capacity!=0||row.occupancy!=0||
                   !owned.contains(row.id))return {};
                parents[n]=row.id;
            }
        }
        std::vector<AutoChannelAction> out;
        for(unsigned n=2;n<=8;++n) {
            const auto parent=parents[n];
            if(!parent.value) {
                if(create_missing_parents)
                    out.push_back({AutoChannelKind::create_parent,root,ChannelId{},parent_name(n),
                        "Main Channel for up to "+std::to_string(n)+" players",0});
                continue;
            }
            std::vector<ChannelId> free_owned;
            std::size_t free_count=0;
            const auto prefix=child_prefix(n);
            for(const auto& row:rows) {
                if(row.parent!=parent||row.capacity!=n||!row.permanent||
                   !row.name.starts_with(prefix)||row.occupancy||has_children.contains(row.id))continue;
                ++free_count;
                if(owned.contains(row.id))free_owned.push_back(row.id);
            }
            std::sort(free_owned.begin(),free_owned.end());
            while(free_count>2&&!free_owned.empty()) {
                auto id=free_owned.back();
                free_owned.pop_back();
                out.push_back({AutoChannelKind::remove_empty,parent,id,by_id.at(id)->name,{},n});
                --free_count;
            }
            while(free_count<2) {
                std::string name;
                for(std::size_t attempt=0;attempt<words.size();++attempt) {
                    const auto word=words[(rotation%words.size()+attempt)%words.size()];
                    auto candidate=prefix+std::string(word);
                    if(names.insert(candidate).second){name=std::move(candidate);break;}
                }
                if(name.empty())return {};
                out.push_back({AutoChannelKind::create_child,parent,ChannelId{},std::move(name),
                    "Subchannel for active players",n});
                ++free_count;
            }
        }
        return out;
    }
};
// Legacy Controls bot navigation. A sole occupant must be this bot,
// not simply any client in the watched channel.
enum class ControlMove { none,to_watch,to_home };
inline std::optional<ControlMove> control_move(std::span<const RankingClient> rows,
    ClientId self,ClientId moved,ChannelId target,ChannelId watch,ChannelId home) {
    if(!self.value||!watch.value||!home.value||watch==home||!valid_ranking_snapshot(rows))return {};
    const RankingClient* own=nullptr;
    std::size_t count=0;
    bool observed_move=false;
    for(const auto& c:rows) {
        if(c.id==self)own=&c;
        if(c.channel==watch)++count;
        if(c.id==moved&&c.channel==target)observed_move=true;
    }
    if(!own)return {};
    if(moved!=self&&target==watch&&observed_move&&own->channel!=watch)return ControlMove::to_watch;
    if(own->channel==watch&&count==1)return ControlMove::to_home;
    return ControlMove::none;
}
struct UserChannelSpec {
    ChannelId parent;
    std::string name,phonetic,topic,description;
};
inline std::optional<UserChannelSpec> user_channel_spec(ChannelId parent,std::string_view name) {
    auto utf16=native_utf8_to_utf16(name);
    if(!parent.value||!utf16||utf16->empty()||utf16->size()>40||
       name.find('\0')!=name.npos||name.find('\r')!=name.npos||name.find('\n')!=name.npos)return {};
    return UserChannelSpec{parent,std::string(name),std::string(name),"Type your topic here",std::string(name)};
}
} // namespace mssv::ranking
