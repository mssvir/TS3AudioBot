// TSLib contributors. Licensed under OSL-3.0.
// Generated notification sets from managed Full/Query dispatchers.
#pragma once
#include "mssv/ts_command_results.h"
#include "mssv/ts_book_projection.h"
#include <functional>
namespace mssv::ts {
inline constexpr NotificationKind full_events[]={NotificationKind::BanList,NotificationKind::ChannelChanged,NotificationKind::ChannelClientPermList,NotificationKind::ChannelCreated,NotificationKind::ChannelDeleted,NotificationKind::ChannelDescriptionChanged,NotificationKind::ChannelEdited,NotificationKind::ChannelGroupClientList,NotificationKind::ChannelGroupList,NotificationKind::ChannelGroupPermList,NotificationKind::ChannelList,NotificationKind::ChannelListFinished,NotificationKind::ChannelMoved,NotificationKind::ChannelPasswordChanged,NotificationKind::ChannelPermissionHints,NotificationKind::ChannelPermList,NotificationKind::ChannelSubscribed,NotificationKind::ChannelUnsubscribed,NotificationKind::ClientChannelGroupChanged,NotificationKind::ClientChatClosed,NotificationKind::ClientChatComposing,NotificationKind::ClientConnectionInfo,NotificationKind::ClientConnectionInfoUpdateRequest,NotificationKind::ClientDbFind,NotificationKind::ClientDbIdFromUid,NotificationKind::ClientDbList,NotificationKind::ClientEnterView,NotificationKind::ClientIds,NotificationKind::ClientLeftView,NotificationKind::ClientMoved,NotificationKind::ClientNameFromDbId,NotificationKind::ClientNameFromUid,NotificationKind::ClientNeededPermissions,NotificationKind::ClientPermissionHints,NotificationKind::ClientPermList,NotificationKind::ClientPoke,NotificationKind::ClientServerGroupAdded,NotificationKind::ClientServerGroupRemoved,NotificationKind::ClientSetServerQueryLogin,NotificationKind::ClientUidFromClid,NotificationKind::ClientUpdated,NotificationKind::CommandError,NotificationKind::ComplainList,NotificationKind::FileDownload,NotificationKind::FileInfo,NotificationKind::FileList,NotificationKind::FileListFinished,NotificationKind::FileTransfer,NotificationKind::FileTransferStatus,NotificationKind::FileUpload,NotificationKind::InitIvExpand,NotificationKind::InitIvExpand2,NotificationKind::InitServer,NotificationKind::OfflineMessage,NotificationKind::OfflineMessageList,NotificationKind::PermFind,NotificationKind::PermList,NotificationKind::PermOverview,NotificationKind::PluginCommand,NotificationKind::ServerConnectionInfo,NotificationKind::ServerEdited,NotificationKind::ServerGroupClientList,NotificationKind::ServerGroupList,NotificationKind::ServerGroupPermList,NotificationKind::ServerGroupsByClientId,NotificationKind::ServerLog,NotificationKind::ServerTempPasswordList,NotificationKind::ServerUpdated,NotificationKind::TextMessage,NotificationKind::TokenAdd,NotificationKind::TokenList,NotificationKind::TokenUsed,NotificationKind::Unknown};
inline constexpr NotificationKind query_events[]={NotificationKind::ChannelChanged,NotificationKind::ChannelCreated,NotificationKind::ChannelDeleted,NotificationKind::ChannelEdited,NotificationKind::ChannelMoved,NotificationKind::ChannelPasswordChanged,NotificationKind::ClientEnterView,NotificationKind::ClientLeftView,NotificationKind::ClientMoved,NotificationKind::ServerEdited,NotificationKind::TextMessage,NotificationKind::TokenUsed,NotificationKind::CommandError,NotificationKind::Unknown};

class NativeClientEvents {
public:
    using Batch=std::function<void(const NativeNotification&)>;
    using Each=std::function<void(const messages::Message&)>;
    struct Handler {Batch process,batch;Each process_each,each;};
private:
    std::map<NotificationKind,Handler> handlers_;
    bool full_,dispatching_=false;
    bool supported(NotificationKind kind)const noexcept{
        auto events=full_?std::span<const NotificationKind>(full_events):std::span<const NotificationKind>(query_events);
        return std::find(events.begin(),events.end(),kind)!=events.end();
    }
public:
    explicit NativeClientEvents(bool full):full_(full){}
    bool bind(NotificationKind kind,Handler h){
        if(dispatching_||!supported(kind))return false;return handlers_.emplace(kind,std::move(h)).second;
    }
    bool dispatch(const NativeNotification& n,std::uint64_t epoch,book::BookProjection* book=nullptr){
        if(dispatching_||!supported(n.kind)||n.kind==NotificationKind::Unknown||n.kind==NotificationKind::CommandError||n.rows.size()>4096)return false;
        for(auto& row:n.rows)if(!row.schema||messages::find_schema(row.schema->name)!=row.schema||!row.schema->notification)return false;
        dispatching_=true;struct Reset{bool& flag;~Reset(){flag=false;}} reset{dispatching_};
        auto i=handlers_.find(n.kind);
        try{
            if(i!=handlers_.end()){if(i->second.process)i->second.process(n);if(i->second.batch)i->second.batch(n);}
            for(auto& row:n.rows){
                if(full_&&book&&!book->apply(epoch,std::span<const messages::Message>(&row,1)))return false;
                if(i!=handlers_.end()){if(i->second.process_each)i->second.process_each(row);if(i->second.each)i->second.each(row);}
            }
        }catch(...){return false;}return true;
    }
};
}
