// TS3AudioBot contributors. Licensed under OSL-3.0.
#pragma once
#include "mssv/ts_catalog_types.h"
#include "mssv/ts_protocol_catalog.h"
#include "mssv/native_resource_playlist.h"
#include "mssv/native_command_dispatcher.h"
#include "mssv/native_rights_matchers.h"
#include <optional>
#include <string>
#include <vector>

namespace mssv {
struct NativeInvokerData {
    ts::catalog::Uid client_uid;
    [[nodiscard]] bool anonymous()const noexcept{return client_uid.value=="anonymous";}
    [[nodiscard]] static NativeInvokerData anonymous_user(){return {ts::catalog::Uid{"anonymous"}};}
};
struct NativeCallerInfo {
    bool api_call=false,skip_rights_checks=false,is_color=false;
    std::int32_t command_complexity_current=0,command_complexity_max=0;
    // Transfer only a budget, never permission bypass. The dispatcher
    // requires an independently admitted authorization callback.
    void apply_budget(NativeCommandContext& c)const noexcept{
        auto remaining=static_cast<std::int64_t>(command_complexity_max)-command_complexity_current;
        c.remaining_complexity=remaining>0?static_cast<std::size_t>(remaining):0;
    }
};
struct NativeClientCall:NativeInvokerData {
    ResourceText text_message;
    std::optional<ts::catalog::ClientDbId> database_id;
    std::optional<ts::catalog::ChannelId> channel_id;
    std::optional<ts::catalog::ClientId> client_id;
    std::optional<ResourceText> nickname;
    std::optional<std::vector<std::uint64_t>> server_groups;
    std::optional<ts::catalog::ChannelGroupId> channel_group;
    std::optional<ts::catalog::TextMessageTargetMode> visibility;
    // Use only for trusted, authenticated transport events. Never build
    // rights context from a user-controlled request body or claimed UID.
    // The returned borrowed views require this object to remain alive.
    void apply_trusted_ts_context(NativeRightsContext& c)const noexcept{
        c.is_api=false;
        c.client_uid=client_uid.value;
        c.server_groups=server_groups?std::span<const std::uint64_t>(*server_groups):std::span<const std::uint64_t>{};
        c.channel_group=channel_group?std::optional<std::uint64_t>(channel_group->value):std::nullopt;
        c.visibility=visibility?std::optional<std::uint32_t>(static_cast<std::uint32_t>(*visibility)):std::nullopt;
    }
};
struct NativePlayInfoEvent {
    NativeInvokerData invoker;
    NativePlayResource play_resource;
    std::optional<ResourceText> source_link;
    const NativeAudioResource& resource_data()const noexcept{return play_resource.resource;}
    const std::optional<NativePlayInfo>& play_info()const noexcept{return play_resource.play_info;}
};
struct NativeSongEndEvent {bool song_ended_by_callback=false;};
struct NativeSongInfoChanged {
    std::optional<ResourceText> title;
    std::optional<std::uint64_t> source_generation;
};
}
