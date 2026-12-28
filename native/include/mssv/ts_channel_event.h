// Licensed under the Open Software License v. 3.0.
#ifndef MSSV_TS_CHANNEL_EVENT_H
#define MSSV_TS_CHANNEL_EVENT_H
#include "mssv/ts_client_event.h"

namespace mssv::ts {
enum class ChannelEventKind { listed,created,moved,edited,deleted,subscribed,unsubscribed,list_finished };
struct ChannelEventView {
    ChannelEventKind kind=ChannelEventKind::listed;
    std::uint64_t channel_id=0;
    std::optional<std::uint64_t> parent_id,order;
    std::optional<std::string_view> name;
};
// Bounded typed routing metadata from generated managed channel messages.
// Expand shared leading fields using the existing managed-compatible
// helper. Borrowed escaped names remain valid only while wire is alive.
// Atomic output on rejection; no mutation of a channel tree or subscription.
[[nodiscard]] inline std::optional<std::size_t> parse_channel_events(
    std::string_view wire,std::span<ChannelEventView> out) noexcept
{
    ParsedCommandText parsed{};
    const auto classified=classify_incoming_command(wire,parsed);
    if(classified.kind!=IncomingCommandKind::notification)return std::nullopt;
    ChannelEventKind kind;
    switch(classified.notification){
    case NotificationKind::ChannelList:kind=ChannelEventKind::listed;break;
    case NotificationKind::ChannelCreated:kind=ChannelEventKind::created;break;
    case NotificationKind::ChannelMoved:kind=ChannelEventKind::moved;break;
    case NotificationKind::ChannelEdited:kind=ChannelEventKind::edited;break;
    case NotificationKind::ChannelDeleted:kind=ChannelEventKind::deleted;break;
    case NotificationKind::ChannelSubscribed:kind=ChannelEventKind::subscribed;break;
    case NotificationKind::ChannelUnsubscribed:kind=ChannelEventKind::unsubscribed;break;
    case NotificationKind::ChannelListFinished:
        if(parsed.row_count||out.empty())return std::nullopt;
        out[0]={ChannelEventKind::list_finished,0,{},{},{}};return 1;
    default:return std::nullopt;
    }
    if(!parsed.row_count||parsed.row_count>out.size())return std::nullopt;
    std::array<ChannelEventView,command_row_limit> staged{};
    std::array<CommandField,command_field_limit> fields{};
    for(std::size_t row=0;row<parsed.row_count;++row){
        const auto count=expand_shared_command_row(parsed,row,fields);
        if(!count)return std::nullopt;
        auto& event=staged[row];event.kind=kind;
        for(std::size_t i=0;i<*count;++i){
            const auto& f=fields[i];
            const bool order_key=kind==ChannelEventKind::moved?f.key=="order":f.key=="channel_order";
            if(f.key=="cid"||f.key=="cpid"||order_key){
                const auto v=client_event_detail::decimal<std::uint64_t>(f.value);
                if(!v)return std::nullopt;
                if(f.key=="cid")event.channel_id=*v;
                else if(f.key=="cpid")event.parent_id=*v;
                else event.order=*v;
            }else if(f.key=="channel_name")event.name=f.value;
        }
        if(!event.channel_id)return std::nullopt;
        if((kind==ChannelEventKind::listed||kind==ChannelEventKind::created||
            kind==ChannelEventKind::moved)&&(!event.parent_id||!event.order))return std::nullopt;
        if((event.parent_id&&*event.parent_id==event.channel_id)||
            (event.order&&*event.order==event.channel_id))return std::nullopt;
        for(std::size_t i=0;i<row;++i)
            if(staged[i].channel_id==event.channel_id)return std::nullopt;
    }
    std::copy_n(staged.begin(),parsed.row_count,out.begin());
    return parsed.row_count;
}
} // namespace mssv::ts
#endif
