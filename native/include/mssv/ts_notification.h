// Licensed under the Open Software License v. 3.0.
#ifndef MSSV_TS_NOTIFICATION_H
#define MSSV_TS_NOTIFICATION_H
#include "mssv/ts_command_text.h"
#include <cstdint>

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
// Only enum values and a bounded byte count can escape a failed parse.
struct CommandLexicalDiagnostic {
    CommandTextIssue issue=CommandTextIssue::none;
    NotificationKind notification=NotificationKind::Unknown;
    std::size_t size=0;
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
    // and response rows. Keep unknown commands and bootstrap/error parsing strict.
    const bool known_notification=kind!=NotificationKind::Unknown&&kind!=NotificationKind::CommandError&&
        kind!=NotificationKind::InitIvExpand&&kind!=NotificationKind::InitIvExpand2;
    const auto dialect=known_notification||mode==CommandTextKind::response?
        CommandTextDialect::server_empty_fields:CommandTextDialect::strict;
    CommandTextIssue issue{};
    if(!parse_command_text(wire,mode,out,diagnostic?&issue:nullptr,dialect)||out.option_count!=0){
        if(diagnostic)*diagnostic={issue==CommandTextIssue::none?CommandTextIssue::incoming_option:issue,kind,wire.size()};
        out={};return {};
    }
    if(mode==CommandTextKind::response)return {IncomingCommandKind::response,NotificationKind::Unknown};
    if(kind==NotificationKind::CommandError)return {IncomingCommandKind::command_error,kind};
    if(kind==NotificationKind::Unknown)return {IncomingCommandKind::unknown_notification,kind};
    return {IncomingCommandKind::notification,kind};
}
} // namespace mssv::ts
#endif
