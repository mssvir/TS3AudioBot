// TSLib contributors. Licensed under OSL-3.0.
// Native command request/response descriptors for shared Full/Query wrappers.
#pragma once
#include "mssv/ts_command_builder.h"
#include "mssv/ts_command_results.h"
#include "mssv/ts_connection_data.h"
namespace mssv::ts {
struct NativeBaseRequest{
    TsCommandBuilder command;
    const messages::MessageSchema* response=nullptr;
    std::optional<NotificationKind> notification;
    bool single=false;
};
inline std::optional<NativeBaseRequest> native_base_request(TsCommandBuilder command,std::string_view schema={},
    std::optional<NotificationKind> notification={},bool single=false){
    if(!command.serialize())return {};
    auto* response=schema.empty()?nullptr:messages::find_schema(schema);
    if(!schema.empty()&&!response)return {};
    return NativeBaseRequest{std::move(command),response,notification,single};
}
inline CommandResult<std::vector<messages::Message>> native_base_decode(const NativeBaseRequest& request,std::string_view text,
    const catalog::PermissionTransform* table=nullptr){
    using R=CommandResult<std::vector<messages::Message>>;
    if(!request.response)return R::success({});
    if(text.empty())return request.single?R::failure(NativeCommandFailure::no_result()):R::success({});
    auto rows=messages::decode(text,CommandTextKind::response,*request.response,table);
    if(!rows)return R::failure(NativeCommandFailure::parser());
    if(request.single){if(rows->empty())return R::failure(NativeCommandFailure::no_result());rows->resize(1);}
    return R::success(std::move(*rows));
}
namespace base_commands {
inline std::optional<NativeBaseRequest> client_info(catalog::ClientId id){
    TsCommandBuilder c("clientinfo");if(!id.value||!c.add("clid",id))return {};return native_base_request(std::move(c),"ClientInfo",{},true);
}
inline std::optional<NativeBaseRequest> client_db_info(catalog::ClientDbId id){
    TsCommandBuilder c("clientdbinfo");if(!id.value||!c.add("cldbid",id))return {};return native_base_request(std::move(c),"ClientDbInfo",{},true);
}
inline std::optional<NativeBaseRequest> client_list(std::span<const std::string_view> options={}){
    TsCommandBuilder c("clientlist");for(auto o:options)if(!c.add_option(o))return {};return native_base_request(std::move(c),"ClientList");
}
inline std::optional<NativeBaseRequest> channel_info(catalog::ChannelId id){
    TsCommandBuilder c("channelinfo");if(!id.value||!c.add("cid",id))return {};return native_base_request(std::move(c),"ChannelInfoResponse");
}
inline std::optional<NativeBaseRequest> channel_list(std::span<const std::string_view> options={}){
    TsCommandBuilder c("channellist");for(auto o:options)if(!c.add_option(o))return {};return native_base_request(std::move(c),"ChannelListResponse");
}
inline std::optional<NativeBaseRequest> channel_move(catalog::ChannelId id,std::optional<catalog::ChannelId> parent={},std::optional<catalog::ChannelId> order={}){
    TsCommandBuilder c("channelmove");if(!id.value||!c.add("cid",id)||!c.add("cpid",parent)||!c.add("order",order))return {};return native_base_request(std::move(c));
}
inline std::optional<NativeBaseRequest> channel_delete(catalog::ChannelId id,bool force=false){
    TsCommandBuilder c("channeldelete");if(!id.value||!c.add("cid",id)||!c.add("force",force))return {};return native_base_request(std::move(c));
}
inline std::optional<NativeBaseRequest> group_client(bool add,catalog::ServerGroupId group,catalog::ClientDbId id){
    TsCommandBuilder c(add?"servergroupaddclient":"servergroupdelclient");if(!group.value||!id.value||!c.add("sgid",group)||!c.add("cldbid",id))return {};return native_base_request(std::move(c));
}
inline std::optional<NativeBaseRequest> server_groups(catalog::ClientDbId id){
    TsCommandBuilder c("servergroupsbyclientid");if(!id.value||!c.add("cldbid",id))return {};
    return native_base_request(std::move(c),"ServerGroupsByClientId",NotificationKind::ServerGroupsByClientId);
}
inline std::optional<NativeBaseRequest> file_upload(catalog::ChannelId channel,std::string_view path,std::string_view password,
    std::uint16_t id,std::uint64_t size,bool overwrite,bool resume){
    TsCommandBuilder c("ftinitupload");
    if(path.empty()||!id||!c.add("cid",channel)||!c.add("name",path)||!c.add("cpw",password)||!c.add("clientftfid",id)||
       !c.add("size",size)||!c.add("overwrite",overwrite)||!c.add("resume",resume))return {};
    return native_base_request(std::move(c),"FileUpload",NotificationKind::FileUpload,true);
}
inline std::optional<NativeBaseRequest> file_download(catalog::ChannelId channel,std::string_view path,std::string_view password,
    std::uint16_t id,std::uint64_t seek){
    TsCommandBuilder c("ftinitdownload");
    if(path.empty()||!id||!c.add("cid",channel)||!c.add("name",path)||!c.add("cpw",password)||!c.add("clientftfid",id)||!c.add("seekpos",seek))return {};
    return native_base_request(std::move(c),"FileDownload",NotificationKind::FileDownload,true);
}
inline std::optional<NativeBaseRequest> file_stop(std::uint16_t id,bool remove){
    TsCommandBuilder c("ftstop");if(!id||!c.add("serverftfid",id)||!c.add("delete",remove))return {};return native_base_request(std::move(c));
}
inline std::optional<NativeBaseRequest> file_list(catalog::ChannelId channel,std::string_view path,std::string_view password={}){
    TsCommandBuilder c("ftgetfilelist");if(!c.add("cid",channel)||!c.add("path",path)||!c.add("cpw",password))return {};
    return native_base_request(std::move(c),"FileList",NotificationKind::FileList);
}
inline std::optional<NativeBaseRequest> client_db_id(catalog::Uid uid){
    TsCommandBuilder c("clientgetdbidfromuid");if(!uid.valid()||!c.add("cluid",uid))return {};
    return native_base_request(std::move(c),"ClientDbIdFromUid",NotificationKind::ClientDbIdFromUid,true);
}
inline std::optional<NativeBaseRequest> query_login(std::string_view username,std::string_view password){
    TsCommandBuilder c("login");if(username.empty()||!c.add("client_login_name",username)||!c.add("client_login_password",password))return {};return native_base_request(std::move(c));
}
inline std::optional<NativeBaseRequest> query_use(unsigned value,bool by_port){
    TsCommandBuilder c("use");if(!value||(by_port&&value>65535)||!c.add(by_port?"port":"sid",value))return {};return native_base_request(std::move(c));
}
inline std::optional<NativeBaseRequest> query_notify(std::string_view event,std::optional<catalog::ChannelId> id={}){
    TsCommandBuilder c("servernotifyregister");
    if(event!="textprivate"&&event!="textchannel"&&event!="textserver"&&event!="channel"&&event!="server")return {};
    if(!c.add("event",event)||!c.add("id",id))return {};
    return native_base_request(std::move(c));
}
}
}
