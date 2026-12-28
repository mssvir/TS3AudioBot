// Licensed under the Open Software License v. 3.0.
#ifndef MSSV_TS_CHANNEL_MEMBERSHIP_H
#define MSSV_TS_CHANNEL_MEMBERSHIP_H
#include "mssv/ts_command_response.h"
#include "mssv/ts_channel_event.h"

namespace mssv::ts {
// Point-in-time membership evidence, not a permission grant or durable
// authorization. The owner must use the authenticated ordered response
// to its own clientinfo request, with the same epoch and request token.
// A TeaSpeak notification row must first be correlated by the response lane.
// It must separately stop audio on channel changes/disconnects.
// Stable diagnostic numbers; never return field contents or identifiers.
enum class ChannelSnapshotIssue : std::uint8_t {
    none=0,invalid_expectation=1,not_completed=2,missing_request=3,
    token_mismatch=4,missing_error=5,server_error=6,empty_body=7,
    invalid_syntax=8,row_shape=9,invalid_channel=10,missing_channel=11,
    wrong_channel=12,missing_uid=13,uid_mismatch=14,client_id_mismatch=15
};
[[nodiscard]] inline ChannelSnapshotIssue inspect_self_channel_snapshot(
    const ResponseResult& response,std::uint64_t token,std::uint64_t expected_channel,
    std::string_view expected_uid,std::uint16_t expected_client) noexcept
{
    using I=ChannelSnapshotIssue;
    if(!token||!expected_channel||!expected_client||expected_uid.size()!=28)return I::invalid_expectation;
    if(response.kind!=ResponseInput::completed)return I::not_completed;
    if(!response.request)return I::missing_request;
    if(response.request->token!=token)return I::token_mismatch;
    if(!response.error)return I::missing_error;
    if(!response.error->ok())return I::server_error;
    if(response.body.empty())return I::empty_body;
    ParsedCommandText parsed{};
    if(!parse_command_text(response.body,CommandTextKind::response,parsed,nullptr,
        CommandTextDialect::server_empty_fields))return I::invalid_syntax;
    if(parsed.row_count!=1||parsed.option_count)return I::row_shape;
    std::uint64_t channel=0;
    bool uid_present=false,uid_matches=false;
    for(std::size_t i=0;i<parsed.field_count;++i){
        const auto& field=parsed.fields[i];
        if(field.key=="cid"){
            const auto v=std::from_chars(field.value.data(),
                field.value.data()+field.value.size(),channel);
            if(v.ec!=std::errc{}||v.ptr!=field.value.data()+field.value.size()||!channel)
                return I::invalid_channel;
        }else if(field.key=="clid"){
            // TeamSpeak's unnamed ClientInfo row need not echo clid.
            // If the server supplies it, it must agree with InitServer.
            if(client_event_detail::decimal<std::uint16_t>(field.value)!=expected_client)
                return I::client_id_mismatch;
        }else if(field.key=="client_unique_identifier"){
            uid_present=true;
            std::array<char,28> uid{};
            const auto n=unescape_command_value(field.value,uid);
            uid_matches=n&&*n==uid.size()&&std::string_view(uid.data(),uid.size())==expected_uid;
        }
    }
    if(!channel)return I::missing_channel;
    if(channel!=expected_channel)return I::wrong_channel;
    if(!uid_present)return I::missing_uid;
    if(!uid_matches)return I::uid_mismatch;
    return I::none;
}
[[nodiscard]] inline bool verify_self_channel_snapshot(
    const ResponseResult& response,std::uint64_t token,std::uint64_t expected_channel,
    std::string_view expected_uid,std::uint16_t expected_client) noexcept
{
    return inspect_self_channel_snapshot(response,token,expected_channel,expected_uid,expected_client)==
        ChannelSnapshotIssue::none;
}
// Diagnostic-only shape of a clientinfo notification. Never use these
// flags as authorization or as a substitute for a correlated response.
[[nodiscard]] inline unsigned inspect_clientinfo_notification_shape(
    std::string_view wire,std::uint16_t client,std::uint64_t channel,
    std::string_view uid) noexcept
{
    ParsedCommandText parsed{};
    if(!parse_command_text(wire,CommandTextKind::named,parsed,nullptr,
        CommandTextDialect::server_empty_fields)||parsed.name!="notifyclientinfo")
        return 0;
    unsigned bits=1; // syntax
    if(parsed.row_count!=1||parsed.option_count)return bits;
    bits|=2; // single row
    const auto numeric_match=[](std::string_view value,std::uint64_t expected){
        std::uint64_t actual=0;
        const auto n=std::from_chars(value.data(),value.data()+value.size(),actual);
        return expected&&n.ec==std::errc{}&&n.ptr==value.data()+value.size()&&actual==expected;
    };
    for(std::size_t i=0;i<parsed.field_count;++i){
        const auto& field=parsed.fields[i];
        if(field.key=="clid"){
            bits|=4;if(numeric_match(field.value,client))bits|=8;
        }else if(field.key=="cid"){
            bits|=16;if(numeric_match(field.value,channel))bits|=32;
        }else if(field.key=="client_unique_identifier"){
            bits|=64;
            std::array<char,28> decoded{};
            const auto n=unescape_command_value(field.value,decoded);
            if(n&&*n==decoded.size()&&std::string_view(decoded.data(),decoded.size())==uid)
                bits|=128;
        }else if(field.key=="return_code"){
            bits|=256;
        }else if(field.key=="ctid"){
            bits|=512;if(numeric_match(field.value,channel))bits|=1024;
        }else if(field.key=="client_channel_id"){
            bits|=2048;if(numeric_match(field.value,channel))bits|=4096;
        }
    }
    return bits;
}
// A fail-closed, serialized policy for a future explicitly authorized
// channel-audio owner. A successful self snapshot is necessary but not a
// permission grant. Feed only admitted authenticated notifications.
// Revoke before sending/staging more audio on an observed move/leave or
// deletion, and close on transport failure. In-flight UDP and notifications
// not yet delivered are outside this policy; it is not an atomic server lock.
enum class ChannelPlaybackState { inactive,awaiting_snapshot,verified,revoked };
class ChannelPlaybackGuard final {
public:
    [[nodiscard]] bool begin(std::uint64_t epoch,std::uint16_t client,
        std::uint64_t channel,std::uint64_t token,std::string_view uid) noexcept
    {
        if(!epoch||epoch<=epoch_||!client||!channel||!token||uid.size()!=uid_.size())
            return false;
        epoch_=epoch;client_=client;channel_=channel;token_=token;
        std::copy(uid.begin(),uid.end(),uid_.begin());
        state_=ChannelPlaybackState::awaiting_snapshot;
        return true;
    }
    [[nodiscard]] ChannelPlaybackState state() const noexcept {return state_;}
    [[nodiscard]] bool permits(std::uint64_t epoch) const noexcept
    {return epoch&&epoch==epoch_&&state_==ChannelPlaybackState::verified;}
    [[nodiscard]] bool confirm_snapshot(std::uint64_t epoch,const ResponseResult& response) noexcept
    {
        if(epoch!=epoch_||state_!=ChannelPlaybackState::awaiting_snapshot)return false;
        if(!verify_self_channel_snapshot(response,token_,channel_,
            {uid_.data(),uid_.size()},client_)){revoke();return false;}
        state_=ChannelPlaybackState::verified;
        return true;
    }
    // Returns false for a stale/closed/revoked epoch or invalid relevant
    // notification. Other clients' well-formed notifications cannot grant
    // permission. Any self move (even to the approved channel) invalidates
    // the snapshot; no automatic recovery on a subsequent enter.
    [[nodiscard]] bool observe(std::uint64_t epoch,std::string_view wire) noexcept
    {
        if(epoch!=epoch_||(state_!=ChannelPlaybackState::awaiting_snapshot&&
            state_!=ChannelPlaybackState::verified))return false;
        command_detail::skip_spaces(wire);
        const auto name=wire.substr(0,wire.find(' '));
        const auto kind=notification_kind(name);
        if(kind==NotificationKind::ClientEnterView||kind==NotificationKind::ClientMoved||
            kind==NotificationKind::ClientLeftView){
            std::array<ClientEventView,command_row_limit> events{};
            const auto count=parse_client_events(wire,events);
            if(!count){revoke();return false;}
            for(const auto& event:std::span{events}.first(*count)){
                if(event.client_id!=client_)continue;
                if(event.kind!=ClientEventKind::enter||event.target_channel!=channel_||
                    state_==ChannelPlaybackState::verified){revoke();return false;}
            }
        }else if(kind==NotificationKind::ChannelDeleted){
            std::array<ChannelEventView,command_row_limit> events{};
            const auto count=parse_channel_events(wire,events);
            if(!count){revoke();return false;}
            for(const auto& event:std::span{events}.first(*count))
                if(event.channel_id==channel_){revoke();return false;}
        }
        return true;
    }
    void close(std::uint64_t epoch) noexcept {if(epoch&&epoch==epoch_)revoke();}
private:
    void revoke() noexcept
    {
        state_=ChannelPlaybackState::revoked;uid_.fill(0);
    }
    std::array<char,28> uid_{};
    std::uint64_t epoch_=0,channel_=0,token_=0;
    std::uint16_t client_=0;
    ChannelPlaybackState state_=ChannelPlaybackState::inactive;
};
} // namespace mssv::ts
#endif
