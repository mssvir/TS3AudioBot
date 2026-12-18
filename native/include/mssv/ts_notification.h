// Licensed under the Open Software License v. 3.0.
#ifndef MSSV_TS_NOTIFICATION_H
#define MSSV_TS_NOTIFICATION_H
#include "mssv/ts_command_text.h"
#include <cstdint>
#include <utility>

namespace mssv::ts {
// Local enum, not serialized. Names correspond to the managed
// GetToClientNotificationType table in TSLib/Generated/Messages.cs.
enum class NotificationKind : std::uint8_t {
    Unknown,
    BanList,
    ChannelChanged,
    ChannelClientPermList,
    ChannelCreated,
    ChannelDeleted,
    ChannelDescriptionChanged,
    ChannelEdited,
    ChannelGroupClientList,
    ChannelGroupList,
    ChannelGroupPermList,
    ChannelList,
    ChannelListFinished,
    ChannelMoved,
    ChannelPasswordChanged,
    ChannelPermissionHints,
    ChannelPermList,
    ChannelSubscribed,
    ChannelUnsubscribed,
    ClientChannelGroupChanged,
    ClientChatClosed,
    ClientChatComposing,
    ClientConnectionInfo,
    ClientConnectionInfoUpdateRequest,
    ClientDbFind,
    ClientDbIdFromUid,
    ClientDbList,
    ClientEnterView,
    ClientIds,
    ClientLeftView,
    ClientMoved,
    ClientNameFromDbId,
    ClientNameFromUid,
    ClientNeededPermissions,
    ClientPermissionHints,
    ClientPermList,
    ClientPoke,
    ClientServerGroupAdded,
    ClientServerGroupRemoved,
    ClientSetServerQueryLogin,
    ClientUidFromClid,
    ClientUpdated,
    CommandError,
    ComplainList,
    FileDownload,
    FileInfo,
    FileList,
    FileListFinished,
    FileTransfer,
    FileTransferStatus,
    FileUpload,
    InitIvExpand,
    InitIvExpand2,
    InitServer,
    OfflineMessage,
    OfflineMessageList,
    PermFind,
    PermList,
    PermOverview,
    PluginCommand,
    ServerConnectionInfo,
    ServerEdited,
    ServerGroupClientList,
    ServerGroupList,
    ServerGroupPermList,
    ServerGroupsByClientId,
    ServerLog,
    ServerTempPasswordList,
    ServerUpdated,
    TextMessage,
    TokenAdd,
    TokenList,
    TokenUsed,
};
struct NotificationName {std::string_view wire;NotificationKind kind;};
inline constexpr std::array<NotificationName,72> notification_names{{
    {"channellist",NotificationKind::ChannelList},
    {"channellistfinished",NotificationKind::ChannelListFinished},
    {"error",NotificationKind::CommandError},
    {"initivexpand",NotificationKind::InitIvExpand},
    {"initivexpand2",NotificationKind::InitIvExpand2},
    {"initserver",NotificationKind::InitServer},
    {"notifybanlist",NotificationKind::BanList},
    {"notifychannelchanged",NotificationKind::ChannelChanged},
    {"notifychannelclientpermlist",NotificationKind::ChannelClientPermList},
    {"notifychannelcreated",NotificationKind::ChannelCreated},
    {"notifychanneldeleted",NotificationKind::ChannelDeleted},
    {"notifychanneldescriptionchanged",NotificationKind::ChannelDescriptionChanged},
    {"notifychanneledited",NotificationKind::ChannelEdited},
    {"notifychannelgroupclientlist",NotificationKind::ChannelGroupClientList},
    {"notifychannelgrouplist",NotificationKind::ChannelGroupList},
    {"notifychannelgrouppermlist",NotificationKind::ChannelGroupPermList},
    {"notifychannelmoved",NotificationKind::ChannelMoved},
    {"notifychannelpasswordchanged",NotificationKind::ChannelPasswordChanged},
    {"notifychannelpermhints",NotificationKind::ChannelPermissionHints},
    {"notifychannelpermlist",NotificationKind::ChannelPermList},
    {"notifychannelsubscribed",NotificationKind::ChannelSubscribed},
    {"notifychannelunsubscribed",NotificationKind::ChannelUnsubscribed},
    {"notifyclientchannelgroupchanged",NotificationKind::ClientChannelGroupChanged},
    {"notifyclientchatclosed",NotificationKind::ClientChatClosed},
    {"notifyclientchatcomposing",NotificationKind::ClientChatComposing},
    {"notifyclientdbfind",NotificationKind::ClientDbFind},
    {"notifyclientdbidfromuid",NotificationKind::ClientDbIdFromUid},
    {"notifyclientdblist",NotificationKind::ClientDbList},
    {"notifycliententerview",NotificationKind::ClientEnterView},
    {"notifyclientids",NotificationKind::ClientIds},
    {"notifyclientleftview",NotificationKind::ClientLeftView},
    {"notifyclientmoved",NotificationKind::ClientMoved},
    {"notifyclientnamefromdbid",NotificationKind::ClientNameFromDbId},
    {"notifyclientnamefromuid",NotificationKind::ClientNameFromUid},
    {"notifyclientneededpermissions",NotificationKind::ClientNeededPermissions},
    {"notifyclientpermhints",NotificationKind::ClientPermissionHints},
    {"notifyclientpermlist",NotificationKind::ClientPermList},
    {"notifyclientpoke",NotificationKind::ClientPoke},
    {"notifyclientserverqueryloginpassword",NotificationKind::ClientSetServerQueryLogin},
    {"notifyclientuidfromclid",NotificationKind::ClientUidFromClid},
    {"notifyclientupdated",NotificationKind::ClientUpdated},
    {"notifycomplainlist",NotificationKind::ComplainList},
    {"notifyconnectioninfo",NotificationKind::ClientConnectionInfo},
    {"notifyconnectioninforequest",NotificationKind::ClientConnectionInfoUpdateRequest},
    {"notifyfileinfo",NotificationKind::FileInfo},
    {"notifyfilelist",NotificationKind::FileList},
    {"notifyfilelistfinished",NotificationKind::FileListFinished},
    {"notifyfiletransferlist",NotificationKind::FileTransfer},
    {"notifymessage",NotificationKind::OfflineMessage},
    {"notifymessagelist",NotificationKind::OfflineMessageList},
    {"notifypermfind",NotificationKind::PermFind},
    {"notifypermissionlist",NotificationKind::PermList},
    {"notifypermoverview",NotificationKind::PermOverview},
    {"notifyplugincmd",NotificationKind::PluginCommand},
    {"notifyserverconnectioninfo",NotificationKind::ServerConnectionInfo},
    {"notifyserveredited",NotificationKind::ServerEdited},
    {"notifyservergroupclientadded",NotificationKind::ClientServerGroupAdded},
    {"notifyservergroupclientdeleted",NotificationKind::ClientServerGroupRemoved},
    {"notifyservergroupclientlist",NotificationKind::ServerGroupClientList},
    {"notifyservergrouplist",NotificationKind::ServerGroupList},
    {"notifyservergrouppermlist",NotificationKind::ServerGroupPermList},
    {"notifyservergroupsbyclientid",NotificationKind::ServerGroupsByClientId},
    {"notifyserverlog",NotificationKind::ServerLog},
    {"notifyservertemppasswordlist",NotificationKind::ServerTempPasswordList},
    {"notifyserverupdated",NotificationKind::ServerUpdated},
    {"notifystartdownload",NotificationKind::FileDownload},
    {"notifystartupload",NotificationKind::FileUpload},
    {"notifystatusfiletransfer",NotificationKind::FileTransferStatus},
    {"notifytextmessage",NotificationKind::TextMessage},
    {"notifytokenadd",NotificationKind::TokenAdd},
    {"notifytokenlist",NotificationKind::TokenList},
    {"notifytokenused",NotificationKind::TokenUsed},
}};
static_assert([]{
    for(std::size_t i=1;i<notification_names.size();++i)
        if(!(notification_names[i-1].wire<notification_names[i].wire))return false;
    return true;
}(),"notification names must remain strictly sorted");
[[nodiscard]] inline NotificationKind notification_kind(std::string_view name) noexcept
{
    const auto it=std::lower_bound(notification_names.begin(),notification_names.end(),name,
        [](const NotificationName& entry,std::string_view key){return entry.wire<key;});
    return it!=notification_names.end()&&it->wire==name?it->kind:NotificationKind::Unknown;
}
enum class IncomingCommandKind : std::uint8_t {
    invalid,response,command_error,notification,unknown_notification
};
struct IncomingCommandClass {
    IncomingCommandKind kind=IncomingCommandKind::invalid;
    NotificationKind notification=NotificationKind::Unknown;
};
// Diagnostic-only candidate IDs. Exact comparisons against public protocol
// literals, never an arbitrary token, hash, field value or notification body.
// These names are hypotheses for unmapped login messages, not routing aliases.
enum class UnknownCommandHead : std::uint8_t {
    none,other_notify,other_name,invalid_name,
    notify_client_list,notify_channel_list,notify_client_info,notify_server_info,
    notify_channel_info,notify_client_connection_info,notify_client_connection_info_request,
    notify_channel_list_finished,notify_client_list_finished,notify_client_perm_list,
    notify_server_group_list_finished,notify_channel_group_list_finished,
    client_list,channel_list,client_info,server_info,channel_info,
    client_field,channel_field,server_field,clid,cid,virtualserver_field
};
[[nodiscard]] inline UnknownCommandHead unknown_command_head(std::string_view first) noexcept
{
    using H=UnknownCommandHead;
    constexpr std::array candidates{
        std::pair{std::string_view{"notifyclientlist"},H::notify_client_list},
        std::pair{std::string_view{"notifychannellist"},H::notify_channel_list},
        std::pair{std::string_view{"notifyclientinfo"},H::notify_client_info},
        std::pair{std::string_view{"notifyserverinfo"},H::notify_server_info},
        std::pair{std::string_view{"notifychannelinfo"},H::notify_channel_info},
        std::pair{std::string_view{"notifyclientconnectioninfo"},H::notify_client_connection_info},
        std::pair{std::string_view{"notifyclientconnectioninforequest"},H::notify_client_connection_info_request},
        std::pair{std::string_view{"notifychannellistfinished"},H::notify_channel_list_finished},
        std::pair{std::string_view{"notifyclientlistfinished"},H::notify_client_list_finished},
        std::pair{std::string_view{"notifyclientpermissionlist"},H::notify_client_perm_list},
        std::pair{std::string_view{"notifyservergrouplistfinished"},H::notify_server_group_list_finished},
        std::pair{std::string_view{"notifychannelgrouplistfinished"},H::notify_channel_group_list_finished},
        std::pair{std::string_view{"clientlist"},H::client_list},
        std::pair{std::string_view{"channellist"},H::channel_list},
        std::pair{std::string_view{"clientinfo"},H::client_info},
        std::pair{std::string_view{"serverinfo"},H::server_info},
        std::pair{std::string_view{"channelinfo"},H::channel_info},
        std::pair{std::string_view{"clid"},H::clid},
        std::pair{std::string_view{"cid"},H::cid}
    };
    for(const auto& candidate:candidates)if(first==candidate.first)return candidate.second;
    if(!command_detail::name(first))return H::invalid_name;
    if(first.starts_with("notify"))return H::other_notify;
    if(first.starts_with("client_"))return H::client_field;
    if(first.starts_with("channel_"))return H::channel_field;
    if(first.starts_with("server_"))return H::server_field;
    if(first.starts_with("virtualserver_"))return H::virtualserver_field;
    return H::other_name;
}
// Only enum values and a bounded byte count can escape a failed parse.
struct CommandLexicalDiagnostic {
    CommandTextIssue issue=CommandTextIssue::none;
    NotificationKind notification=NotificationKind::Unknown;
    std::size_t size=0;
    UnknownCommandHead unknown_head=UnknownCommandHead::none;
};
// Classify server-to-client command text, not a datagram. Validate
// lexical structure with existing limits; reject options in incoming
// messages. Empty text is a zero-row response. Unknown named messages
// remain separate from response data (unlike the managed fallback).
// No authentication, phase checks, typed error validation or dispatch;
// the owner must perform those before applying any state changes.
// Output borrows wire; cleared on invalid input.
[[nodiscard]] inline IncomingCommandClass classify_incoming_command(
    std::string_view wire,ParsedCommandText& out,CommandLexicalDiagnostic* diagnostic=nullptr) noexcept
{
    out={};
    if(diagnostic)*diagnostic={};
    if(wire.size()>command_text_limit)return {};
    command_detail::skip_spaces(wire);
    const auto first=wire.substr(0,wire.find_first_of(" |"));
    const auto mode=wire.empty()||first.find('=')!=std::string_view::npos?
        CommandTextKind::response:CommandTextKind::named;
    const auto kind=mode==CommandTextKind::named?notification_kind(first):NotificationKind::Unknown;
    // TeaSpeak encodes empty values without '=' in server notifications
    // and response rows. A real login diagnostic (head 6) also identified
    // notifyclientinfo. Allow that exact server notification's lexical
    // dialect without assigning it a typed meaning or treating it as
    // a correlated clientinfo response. Other unknown names and
    // bootstrap/error parsing remain strict.
    const bool known_notification=kind!=NotificationKind::Unknown&&kind!=NotificationKind::CommandError&&
        kind!=NotificationKind::InitIvExpand&&kind!=NotificationKind::InitIvExpand2;
    const bool observed_client_info=mode==CommandTextKind::named&&first=="notifyclientinfo";
    const auto dialect=known_notification||observed_client_info||mode==CommandTextKind::response?
        CommandTextDialect::server_empty_fields:CommandTextDialect::strict;
    CommandTextIssue issue{};
    if(!parse_command_text(wire,mode,out,diagnostic?&issue:nullptr,dialect)||out.option_count!=0){
        if(diagnostic){
            *diagnostic={issue==CommandTextIssue::none?CommandTextIssue::incoming_option:issue,kind,wire.size()};
            if(kind==NotificationKind::Unknown&&mode==CommandTextKind::named&&issue==CommandTextIssue::bare_field)
                diagnostic->unknown_head=unknown_command_head(first);
        }
        out={};return {};
    }
    if(mode==CommandTextKind::response)return {IncomingCommandKind::response,NotificationKind::Unknown};
    if(kind==NotificationKind::CommandError)return {IncomingCommandKind::command_error,kind};
    if(kind==NotificationKind::Unknown)return {IncomingCommandKind::unknown_notification,kind};
    return {IncomingCommandKind::notification,kind};
}
} // namespace mssv::ts
#endif
