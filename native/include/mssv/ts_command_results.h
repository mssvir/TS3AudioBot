// TSLib contributors. Licensed under OSL-3.0.
#pragma once
#include "mssv/native_result.h"
#include "mssv/ts_command_error.h"
#include "mssv/ts_message_decoder.h"
#include "mssv/ts_notification.h"
#include <algorithm>
#include <optional>
#include <string>
#include <vector>
namespace mssv::ts {
struct NativeCommandFailure {
    catalog::TsErrorCode id=catalog::TsErrorCode::custom_error;
    std::string message;
    std::optional<std::string> extra_message{},return_code{};
    std::optional<std::uint16_t> wire_permission{};
    std::optional<catalog::TsPermission> permission{};
    bool ok()const noexcept{return id==catalog::TsErrorCode::ok;}
    static NativeCommandFailure custom(std::string text){
        return {catalog::TsErrorCode::custom_error,std::move(text)};
    }
    static NativeCommandFailure connection_closed(){return custom("Connection closed");}
    static NativeCommandFailure no_result(){return custom("Result is empty");}
    static NativeCommandFailure parser(){return custom("Result could not be parsed");}
    static NativeCommandFailure timeout(){return custom("Command protocol timout");}
    std::string format()const{
        auto name=catalog::error_name(id);
        auto result=(name.empty()?std::to_string(static_cast<std::uint32_t>(id)):std::string(name))+
            ": the command failed to execute: "+message;
        if(permission&&*permission!=catalog::TsPermission::unknown&&*permission!=catalog::TsPermission::undefined){
            auto p=catalog::permission_name(*permission);
            if(!p.empty())result+=" (missing permission:"+std::string(p)+")";
        }
        return result;
    }
    // Decode/copy borrowed transport data before its buffer is reused.
    // Permission translation requires the authenticated session's table.
    static std::optional<NativeCommandFailure> from_wire(const CommandErrorView& v,
        const catalog::PermissionTransform* table=nullptr){
        auto msg=messages::decode_detail::unescape(v.message);if(!msg)return {};
        NativeCommandFailure out{static_cast<catalog::TsErrorCode>(v.id),std::move(*msg)};
        if(v.extra_message){out.extra_message=messages::decode_detail::unescape(*v.extra_message);if(!out.extra_message)return {};}
        if(v.return_code){out.return_code=messages::decode_detail::unescape(*v.return_code);if(!out.return_code)return {};}
        out.wire_permission=v.failed_permission_id;
        if(table&&v.failed_permission_id)out.permission=table->name(*v.failed_permission_id);
        return out;
    }
};
struct NativeDisconnectEvent {
    catalog::Reason reason=catalog::Reason::UserAction;
    std::optional<NativeCommandFailure> error;
};
struct NativeNotification {
    NotificationKind kind=NotificationKind::Unknown;
    std::vector<messages::Message> rows;
};
template<class T>using CommandResult=NativeResult<T,NativeCommandFailure>;
template<class T> CommandResult<T> first_result(const CommandResult<std::vector<T>>& result){
    if(!result.ok())return CommandResult<T>::failure(result.error());
    if(result.value().empty())return CommandResult<T>::failure(NativeCommandFailure::no_result());
    return CommandResult<T>::success(result.value().front());
}
inline CommandResult<std::vector<messages::Message>> unwrap_notification(
    const CommandResult<NativeNotification>& result,const messages::MessageSchema& expected){
    using R=CommandResult<std::vector<messages::Message>>;
    if(!result.ok())return R::failure(result.error());
    for(const auto& row:result.value().rows)if(row.schema!=&expected)return R::failure(NativeCommandFailure::parser());
    return R::success(result.value().rows);
}
template<class To,class From,class Convert>
CommandResult<To> wrap_interface(const CommandResult<From>& result,Convert convert){
    return result.map(std::move(convert));
}
// Shared ChannelCreateResponse / ChannelCreated projection, with typed
// channel ID and no unchecked downcast.
inline std::optional<std::uint64_t> channel_create_id(const messages::Message& row)noexcept{
    if(!row.schema||(row.schema->name!="ChannelCreateResponse"&&row.schema->name!="ChannelCreated"))return {};
    auto i=row.members.find("ChannelId");if(i==row.members.end())return {};
    auto value=std::get_if<std::uint64_t>(&i->second);
    return value?std::optional<std::uint64_t>(*value):std::nullopt;
}
// Owner-side completion model. The ordered command transport retains its
// exclusive response lane. A notification is supplied ONLY after explicit
// request-specific correlation by that owner, never broadcast by type.
class NativeWaitBlock {
    std::uint64_t deadline_;
    std::vector<NotificationKind> dependencies_;
    std::optional<CommandResult<std::string>> answer_;
    std::optional<NativeNotification> notification_;
    bool disposed_=false;
public:
    explicit NativeWaitBlock(std::uint64_t deadline,std::vector<NotificationKind> dependencies={})
        :deadline_(deadline),dependencies_(std::move(dependencies)){
        if(!deadline_||dependencies_.size()>72)throw std::invalid_argument("invalid wait block");
        for(auto kind:dependencies_)if(kind==NotificationKind::Unknown||kind==NotificationKind::CommandError)
            throw std::invalid_argument("invalid notification dependency");
    }
    bool set_answer(std::string_view body,std::optional<NativeCommandFailure> error,std::uint64_t now){
        if(disposed_||answer_||now>=deadline_||body.size()>command_text_limit)return false;
        using R=CommandResult<std::string>;
        answer_=error&&!error->ok()?R::failure(std::move(*error)):R::success(std::string(body));
        return true;
    }
    bool set_notification(NativeNotification value,std::uint64_t now){
        if(disposed_||notification_||now>=deadline_||value.rows.size()>command_text_limit||
            std::find(dependencies_.begin(),dependencies_.end(),value.kind)==dependencies_.end())return false;
        notification_=std::move(value);return true;
    }
    std::optional<CommandResult<std::vector<messages::Message>>> message(
        std::uint64_t now,const messages::MessageSchema& schema,const catalog::PermissionTransform* table=nullptr)const{
        using R=CommandResult<std::vector<messages::Message>>;
        if(disposed_)return R::failure(NativeCommandFailure::connection_closed());
        if(!answer_){if(now>=deadline_)return R::failure(NativeCommandFailure::timeout());return {};}
        if(!answer_->ok())return R::failure(answer_->error());
        if(answer_->value().empty())return R::success({});
        auto rows=messages::decode(answer_->value(),CommandTextKind::response,schema,table);
        return rows?R::success(std::move(*rows)):R::failure(NativeCommandFailure::parser());
    }
    std::optional<CommandResult<NativeNotification>> notification(std::uint64_t now)const{
        using R=CommandResult<NativeNotification>;
        if(disposed_)return R::failure(NativeCommandFailure::connection_closed());
        if(dependencies_.empty())return R::failure(NativeCommandFailure::custom("This waitblock has no dependent notification"));
        if(answer_&&!answer_->ok())return R::failure(answer_->error());
        if(answer_&&notification_)return R::success(*notification_);
        if(now>=deadline_)return R::failure(NativeCommandFailure::timeout());
        return {};
    }
    void dispose()noexcept{disposed_=true;answer_.reset();notification_.reset();}
};
}
