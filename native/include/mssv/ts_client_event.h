// Licensed under the Open Software License v. 3.0.
#ifndef MSSV_TS_CLIENT_EVENT_H
#define MSSV_TS_CLIENT_EVENT_H
#include "mssv/ts_command_error.h"
#include "mssv/ts_notification.h"

namespace mssv::ts {
enum class ClientEventKind { enter,leave,move };
// Minimal common routing fields from generated ClientEnterView,
// ClientLeftView and ClientMoved. Not a complete client record.
// All strings are escaped borrowed views; source and target 0
// are retained when explicitly present (outside the current view).
struct ClientEventView {
    ClientEventKind kind=ClientEventKind::enter;
    std::uint16_t client_id=0;
    std::optional<std::uint16_t> invoker_id;
    std::optional<std::uint64_t> source_channel,target_channel;
    std::optional<std::int32_t> reason;
    std::optional<std::string_view> nickname,uid,invoker_name,invoker_uid,reason_message;
};
namespace client_event_detail {
template<typename T>
[[nodiscard]] inline std::optional<T> decimal(std::string_view text) noexcept
{
    if(text.empty())return std::nullopt;
    T value{};
    const auto end=text.data()+text.size();
    const auto result=std::from_chars(text.data(),end,value,10);
    if(result.ec!=std::errc{}||result.ptr!=end)return std::nullopt;
    return value;
}
}
// Parse one notification, not a command response. Require a nonzero
// client ID and the target channel for enter/move. Other fields remain
// optional; leave can represent disconnection with no visible target.
// Unknown well-formed fields are ignored. No client table mutation.
[[nodiscard]] inline std::optional<ClientEventView> parse_client_event(
    std::string_view wire) noexcept
{
    ParsedCommandText parsed{};
    const auto classified=classify_incoming_command(wire,parsed);
    if(classified.kind!=IncomingCommandKind::notification||parsed.row_count!=1)
        return std::nullopt;
    ClientEventView result{};
    switch(classified.notification){
    case NotificationKind::ClientEnterView:result.kind=ClientEventKind::enter;break;
    case NotificationKind::ClientLeftView:result.kind=ClientEventKind::leave;break;
    case NotificationKind::ClientMoved:result.kind=ClientEventKind::move;break;
    default:return std::nullopt;
    }
    for(std::size_t i=0;i<parsed.field_count;++i){
        const auto& f=parsed.fields[i];
        if(f.key=="clid"||f.key=="invokerid"){
            const auto v=client_event_detail::decimal<std::uint16_t>(f.value);
            if(!v)return std::nullopt;
            if(f.key=="clid")result.client_id=*v;
            else result.invoker_id=*v;
        }else if(f.key=="cfid"||f.key=="ctid"){
            const auto v=client_event_detail::decimal<std::uint64_t>(f.value);
            if(!v)return std::nullopt;
            if(f.key=="cfid")result.source_channel=*v;
            else result.target_channel=*v;
        }else if(f.key=="reasonid"){
            const auto v=client_event_detail::decimal<std::int32_t>(f.value);
            if(!v)return std::nullopt;
            result.reason=*v;
        }else if(f.key=="client_nickname")result.nickname=f.value;
        else if(f.key=="client_unique_identifier")result.uid=f.value;
        else if(f.key=="invokername")result.invoker_name=f.value;
        else if(f.key=="invokeruid")result.invoker_uid=f.value;
        else if(f.key=="reasonmsg")result.reason_message=f.value;
    }
    if(!result.client_id||
        (result.kind!=ClientEventKind::leave&&!result.target_channel))return std::nullopt;
    return result;
}
} // namespace mssv::ts
#endif
