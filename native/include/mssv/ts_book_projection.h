// TSLib contributors. Licensed under OSL-3.0.
// Owner-local Book projection. Not a replacement for authenticated
// transport's channel/playback guard; partial metadata never grants rights.
#pragma once
#include "mssv/ts_book_mappings.h"
#include <algorithm>
#include <set>
namespace mssv::ts::book {
class BookProjection {
    std::uint64_t epoch_=0,self_=0;
    bool active_=false,complete_=false;
    std::map<std::uint64_t,Record> channels_,clients_,groups_,connections_;
    Record server_;
    static constexpr std::size_t capacity=4096;
    static std::optional<std::uint64_t> number(const messages::Message& m,std::string_view key){
        auto i=m.members.find(key);if(i==m.members.end())return {};
        if(auto p=std::get_if<std::uint64_t>(&i->second))return *p;return {};
    }
    static std::uint64_t number(const Record& r,std::string_view key){
        auto i=r.find(key);if(i==r.end())return 0;
        if(auto p=std::get_if<std::uint64_t>(&i->second))return *p;return 0;
    }
    static bool flag(const messages::Message& m,std::string_view key){
        auto i=m.members.find(key);return i!=m.members.end()&&std::get_if<bool>(&i->second)&&std::get<bool>(i->second);
    }
    static bool copy(Record& r,const messages::Message& m,std::string_view src,std::string_view dst){
        auto i=m.members.find(src);if(i==m.members.end())return false;
        r.insert_or_assign(std::string(dst),i->second);return true;
    }
    static bool replace(std::map<std::uint64_t,Record>& rows,std::uint64_t id,Record r){
        if(!id||(!rows.contains(id)&&rows.size()>=capacity))return false;
        r["Id"]=id;rows.insert_or_assign(id,std::move(r));return true;
    }
    void own_subscribe(){
        auto self=clients_.find(self_);if(self==clients_.end())return;
        auto c=channels_.find(number(self->second,"Channel"));if(c!=channels_.end())c->second["Subscribed"]=true;
    }
    void unlink_order(std::uint64_t id){
        auto i=channels_.find(id);if(i==channels_.end())return;
        auto old=number(i->second,"Order"),parent=number(i->second,"Parent");
        for(auto& [key,row]:channels_)if(key!=id&&number(row,"Parent")==parent&&number(row,"Order")==id){row["Order"]=old;break;}
    }
    void insert_order(std::uint64_t id,std::uint64_t order,std::uint64_t parent){
        for(auto& [key,row]:channels_)if(key!=id&&number(row,"Parent")==parent&&number(row,"Order")==order){row["Order"]=id;break;}
    }
    bool apply_one(const messages::Message& m){
        if(!m.schema||messages::find_schema(m.schema->name)!=m.schema)return false;
        auto kind=m.schema->name;
        auto cid=number(m,"ChannelId").value_or(0),uid=number(m,"ClientId").value_or(0),gid=number(m,"ServerGroupId").value_or(0);
        if(kind=="InitServer"){
            if(!uid)return false;self_=uid;server_.clear();apply_fields(server_,m);copy(server_,m,"ServerIp","Ips");return true;
        }
        if(kind=="ChannelListFinished"){complete_=true;return true;}
        if(kind=="ServerEdited")return apply_fields(server_,m);
        if(kind=="ServerGroupList"){Record row;apply_fields(row,m);return replace(groups_,gid,std::move(row));}
        if(kind=="ChannelCreated"||kind=="ChannelList"){
            if(!cid||channels_.contains(cid)||channels_.size()>=capacity)return false;
            Record row;apply_fields(row,m);copy(row,m,"Order","Order");row["Subscribed"]=false;
            auto order=number(row,"Order"),parent=number(row,"Parent");
            if(order==cid||parent==cid)return false;
            if(kind=="ChannelCreated")insert_order(cid,order,parent);
            return replace(channels_,cid,std::move(row));
        }
        if(kind=="ChannelDeleted"){
            if(!channels_.contains(cid))return false;unlink_order(cid);channels_.erase(cid);
            for(auto i=clients_.begin();i!=clients_.end();){
                if(number(i->second,"Channel")==cid){connections_.erase(i->first);i=clients_.erase(i);}else ++i;
            }return true;
        }
        if(kind=="ChannelEdited"||kind=="ChannelMoved"||kind=="ChannelSubscribed"||kind=="ChannelUnsubscribed"||kind=="ChannelPermissionHints"){
            auto i=channels_.find(cid);if(i==channels_.end())return false;
            auto order=number(m,"Order"),parent=number(m,"ParentId");
            if((order&&*order==cid)||(parent&&*parent==cid))return false;
            if(order||parent)unlink_order(cid);
            apply_fields(i->second,m);
            if(order||parent){
                auto o=order.value_or(number(i->second,"Order")),p=parent.value_or(number(i->second,"Parent"));
                insert_order(cid,o,p);i->second["Order"]=o;i->second["Parent"]=p;
            }
            if(kind=="ChannelSubscribed")i->second["Subscribed"]=true;
            if(kind=="ChannelUnsubscribed"){
                i->second["Subscribed"]=false;
                for(auto it=clients_.begin();it!=clients_.end();){
                    if(number(it->second,"Channel")==cid){connections_.erase(it->first);it=clients_.erase(it);}else ++it;
                }
            }return true;
        }
        if(kind=="ClientEnterView"){
            if(!uid)return false;Record row;apply_fields(row,m);copy(row,m,"ClientType","ClientType");copy(row,m,"ServerGroups","ServerGroups");
            if(flag(m,"IsAway")&&!copy(row,m,"AwayMessage","AwayMessage"))row["AwayMessage"]=std::string{};
            if(!replace(clients_,uid,std::move(row)))return false;connections_.erase(uid);if(uid==self_)own_subscribe();return true;
        }
        if(kind=="ClientLeftView"){clients_.erase(uid);connections_.erase(uid);return uid!=0;}
        if(kind=="ClientConnectionInfo"){
            if(!clients_.contains(uid))return false;Record row;apply_fields(row,m);copy(row,m,"Ip","ClientAddress");return replace(connections_,uid,std::move(row));
        }
        if(kind=="ClientMoved"||kind=="ClientUpdated"||kind=="ClientChannelGroupChanged"||kind=="ClientServerGroupAdded"||kind=="ClientServerGroupRemoved"||kind=="ClientPermissionHints"){
            auto i=clients_.find(uid);if(i==clients_.end())return false;auto& row=i->second;apply_fields(row,m);
            if(kind=="ClientUpdated"){
                copy(row,m,"ServerGroups","ServerGroups");
                if(m.members.contains("IsAway")){
                    if(flag(m,"IsAway")){if(!copy(row,m,"AwayMessage","AwayMessage"))row["AwayMessage"]=std::string{};}
                    else row.erase("AwayMessage");
                }
            }
            if(kind=="ClientServerGroupAdded"||kind=="ClientServerGroupRemoved"){
                if(!gid)return false;
                auto it=row.find("ServerGroups");if(it==row.end())return false;
                auto* groups=std::get_if<std::vector<std::uint64_t>>(&it->second);if(!groups)return false;
                auto p=std::find(groups->begin(),groups->end(),gid);
                if(kind=="ClientServerGroupAdded"&&p==groups->end()){if(groups->size()>=capacity)return false;groups->push_back(gid);}
                if(kind=="ClientServerGroupRemoved"&&p!=groups->end())groups->erase(p);
            }
            if(uid==self_&&kind=="ClientMoved")own_subscribe();return true;
        }
        return true; // notifications without a managed Book update
    }
public:
    bool begin(std::uint64_t epoch){
        if(!epoch||epoch<=epoch_||active_)return false;epoch_=epoch;active_=true;complete_=false;self_=0;
        channels_.clear();clients_.clear();groups_.clear();connections_.clear();server_.clear();return true;
    }
    bool close(std::uint64_t epoch){
        if(!active_||epoch!=epoch_)return false;active_=complete_=false;self_=0;
        channels_.clear();clients_.clear();groups_.clear();connections_.clear();server_.clear();return true;
    }
    bool apply(std::uint64_t epoch,std::span<const messages::Message> rows){
        if(!active_||epoch!=epoch_||rows.empty()||rows.size()>4096)return false;
        auto staged=*this;
        for(auto& row:rows)if(!staged.apply_one(row)){complete_=false;return false;}
        *this=std::move(staged);return true;
    }
    bool complete()const noexcept{return active_&&complete_;}
    const Record* self()const noexcept{auto i=clients_.find(self_);return i==clients_.end()?nullptr:&i->second;}
    const Record* current_channel()const noexcept{
        auto* s=self();if(!s)return nullptr;auto i=channels_.find(number(*s,"Channel"));return i==channels_.end()?nullptr:&i->second;
    }
    const auto& channels()const noexcept{return channels_;}
    const auto& clients()const noexcept{return clients_;}
    const auto& groups()const noexcept{return groups_;}
    const auto& server()const noexcept{return server_;}
};
}
