// KBTS3AudioBot contributors. Licensed under OSL-3.0.
// Native service contracts. Mutating asynchronous operations report a
// definitive result through a callback; an admitted operation completes once.
#pragma once
#include "mssv/ranking_user.h"
#include "mssv/native_call_models.h"
#include "mssv/native_config_repository.h"
#include <functional>
namespace mssv::ranking {
template<class T>using Completion=std::function<void(std::optional<T>)>;
class ICommandRegistry;
struct IChannelManager{
    virtual ~IChannelManager()=default;
    virtual bool does_channel_exist(ts::catalog::ChannelId,Completion<bool>)=0;
    virtual bool create_channel(std::string,Completion<ts::catalog::ChannelId>)=0;
    virtual bool delete_channel(ts::catalog::ChannelId,Completion<bool>)=0;
    virtual bool get_user_count(ts::catalog::ChannelId,Completion<std::int32_t>)=0;
    virtual bool kick_all_users(TSUser,Completion<bool>)=0;
};
struct ICommandHandler{
    virtual ~ICommandHandler()=default;
    virtual bool try_handle_command(const NativeClientCall&,Completion<bool>)=0;
};
struct ICommandModule{
    virtual ~ICommandModule()=default;
    virtual bool register_commands(ICommandRegistry&)=0;
};
struct ILocalizationManager{
    virtual ~ILocalizationManager()=default;
    virtual std::string get_translation(std::string_view,std::string_view)const=0;
    virtual bool load_translations(std::string_view json)=0;
};
struct IServerGroupManager{
    virtual ~IServerGroupManager()=default;
    virtual bool get_user_groups(TSUser,Completion<std::vector<ts::catalog::ServerGroupId>>)=0;
    virtual bool add_user_to_group(ts::catalog::ServerGroupId,TSUser,Completion<bool>)=0;
    virtual bool remove_user_from_group(ts::catalog::ServerGroupId,TSUser,Completion<bool>)=0;
};
struct IUserRepository{
    using Predicate=std::function<bool(const TSUser&)>;
    virtual ~IUserRepository()=default;
    virtual std::optional<TSUser> find_one(const ts::catalog::Uid&)=0;
    virtual std::optional<TSUser> find_one_by_name(std::string_view)=0;
    virtual std::optional<TSUser> find_one_by_predicate(const Predicate&)=0;
    virtual NativeConfigIo insert(TSUser&)=0;
    virtual NativeConfigIo upsert(TSUser&)=0;
    virtual NativeConfigIo update(const TSUser&)=0;
    virtual std::optional<TSUser> find_by_id(std::string_view)=0;
    virtual std::optional<std::vector<TSUser>> get_all()=0;
};
struct IUserStatusUpdater{
    virtual ~IUserStatusUpdater()=default;
    virtual bool check_user(Completion<bool>)=0;
};
}
