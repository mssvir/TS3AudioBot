// KBTS3AudioBot contributors. Licensed under OSL-3.0.
// DateTime and TimeSpan fields are signed managed 100ns ticks.
#pragma once
#include "mssv/ts_catalog_types.h"
namespace mssv::ranking {
struct TSUser {
    std::string Id{};
    ts::catalog::Uid UserID{};
    ts::catalog::ClientId ClientID{};
    std::string Name{};
    float Score=0.0f;
    std::string Nickname{};
    bool SetupDone=false;
    bool SkipSetup=false;
    bool AcceptedRules=false;
    std::int32_t SetupStep=0;
    bool WantsOwnChannel=false;
    bool WantsOwnChannelNotificationSend=false;
    std::int64_t SetupDate{};
    std::int64_t LastUpdate{};
    std::int64_t LastNotification{};
    std::string SteamID{};
    bool NotificationSend=false;
    bool DailyStatusEnabled=true;
    std::string CountryCode="en";
    bool RankingEnabled=true;
    ts::catalog::ChannelId ChannelID{};
    std::uint64_t ChannelIDInt=0;
    bool isOnline=false;
    std::int64_t OnlineTime{};
    std::uint64_t channel_id_value()const noexcept{return ChannelID.value;}
    void set_channel_id_value(std::uint64_t id)noexcept{ChannelID=ts::catalog::ChannelId{id};}
};
}
