// KBTS3AudioBot contributors. Licensed under OSL-3.0.
// Historic plugin defaults, never automatically applied to a live server.
#pragma once
#include "mssv/ts_catalog_types.h"
#include <array>
#include <chrono>
namespace mssv::ranking {
struct RankThreshold{std::chrono::minutes online;ts::catalog::ServerGroupId group;};
struct Constants {
    std::array<ts::catalog::ServerGroupId,3> bot_groups{ts::catalog::ServerGroupId{11},ts::catalog::ServerGroupId{47},ts::catalog::ServerGroupId{115}};
    ts::catalog::ServerGroupId admin_group{90},no_afk_group{69},member_group{7};
    ts::catalog::ChannelId online_count_channel{171},afk_channel{18},custom_parent_channel{68};
    std::chrono::hours reset_time{6};std::chrono::minutes afk_time{30},update_interval{2},time_to_allow_channel_creation{30};
    float score_per_tick=0.03f;bool onboarding_enabled=true,send_afk_notice=false,send_daily_message=false;
    std::string message_header=R"MSSV(
[b]══════════════════════════════════════════════[/b]
[b]  [color=#24336b]███[/color][color=#0095db]██[/color]  [color=#24336b]North[/color][color=#0095db]Industries[/color] - Free Secure Gaming Services  [color=#0095db]██[/color][color=#24336b]███[/color]  [/b]
[b]══════════════════════════════════════════════[/b]

)MSSV";
    std::string message_footer=R"MSSV(

[b]══════════════════════════════════════════════[/b]
[b][url=https://north-industries.com]HOME[/url] | [url=https://north-industries.com/news/]NEWS[/url] | [url=https://north-industries.com/teamspeak-connect/#rules]RULES[/url] | [url=https://north-industries.com/teamspeak-help]HELP[/url] | [url=https://teamspeak-servers.org/server/12137/vote/]VOTE[/url] | [url=https://north-industries.com/ts-viewer/]TS-VIEWER[/url] | [url=https://north-industries.com/teamspeak-connect/]SHARE[/url][/b]

[b]Need help? Just type "[color=#00FF00]help[/color]"[/b]

[color=#24336b]North[/color][color=#0095db]Industries[/color] [i]"Your Gaming Journey Starts Here!"[/i]
)MSSV";
    std::vector<RankThreshold> thresholds{
        {std::chrono::minutes{30},ts::catalog::ServerGroupId{23}},
        {std::chrono::minutes{60},ts::catalog::ServerGroupId{24}},
        {std::chrono::minutes{120},ts::catalog::ServerGroupId{25}},
        {std::chrono::minutes{300},ts::catalog::ServerGroupId{26}},
        {std::chrono::minutes{600},ts::catalog::ServerGroupId{27}},
        {std::chrono::minutes{1440},ts::catalog::ServerGroupId{28}},
        {std::chrono::minutes{2880},ts::catalog::ServerGroupId{29}},
        {std::chrono::minutes{5760},ts::catalog::ServerGroupId{30}},
        {std::chrono::minutes{10080},ts::catalog::ServerGroupId{31}},
        {std::chrono::minutes{21600},ts::catalog::ServerGroupId{32}},
        {std::chrono::minutes{43200},ts::catalog::ServerGroupId{33}},
        {std::chrono::minutes{86400},ts::catalog::ServerGroupId{35}},
        {std::chrono::minutes{129600},ts::catalog::ServerGroupId{36}},
        {std::chrono::minutes{172800},ts::catalog::ServerGroupId{37}},
        {std::chrono::minutes{216000},ts::catalog::ServerGroupId{38}},
        {std::chrono::minutes{259200},ts::catalog::ServerGroupId{39}},
        {std::chrono::minutes{302400},ts::catalog::ServerGroupId{40}},
        {std::chrono::minutes{345600},ts::catalog::ServerGroupId{41}},
        {std::chrono::minutes{388800},ts::catalog::ServerGroupId{42}},
        {std::chrono::minutes{432000},ts::catalog::ServerGroupId{43}},
        {std::chrono::minutes{475200},ts::catalog::ServerGroupId{44}},
        {std::chrono::minutes{518400},ts::catalog::ServerGroupId{45}},
        {std::chrono::minutes{568800},ts::catalog::ServerGroupId{46}},
        {std::chrono::minutes{612000},ts::catalog::ServerGroupId{93}},
        {std::chrono::minutes{655200},ts::catalog::ServerGroupId{94}},
        {std::chrono::minutes{698400},ts::catalog::ServerGroupId{95}},
        {std::chrono::minutes{741600},ts::catalog::ServerGroupId{96}},
        {std::chrono::minutes{784800},ts::catalog::ServerGroupId{97}},
        {std::chrono::minutes{828000},ts::catalog::ServerGroupId{98}},
        {std::chrono::minutes{871200},ts::catalog::ServerGroupId{99}},
        {std::chrono::minutes{914400},ts::catalog::ServerGroupId{100}},
        {std::chrono::minutes{957600},ts::catalog::ServerGroupId{101}},
        {std::chrono::minutes{1000800},ts::catalog::ServerGroupId{102}},
        {std::chrono::minutes{1051200},ts::catalog::ServerGroupId{116}},
        {std::chrono::minutes{1094400},ts::catalog::ServerGroupId{117}},
        {std::chrono::minutes{1137600},ts::catalog::ServerGroupId{118}},
        {std::chrono::minutes{1180800},ts::catalog::ServerGroupId{119}},
        {std::chrono::minutes{1224000},ts::catalog::ServerGroupId{120}},
        {std::chrono::minutes{1267200},ts::catalog::ServerGroupId{121}},
        {std::chrono::minutes{1310400},ts::catalog::ServerGroupId{122}},
        {std::chrono::minutes{1353600},ts::catalog::ServerGroupId{123}},
        {std::chrono::minutes{1396800},ts::catalog::ServerGroupId{124}},
        {std::chrono::minutes{1440000},ts::catalog::ServerGroupId{125}},
        {std::chrono::minutes{1483200},ts::catalog::ServerGroupId{126}},
        {std::chrono::minutes{1526400},ts::catalog::ServerGroupId{127}},
        {std::chrono::minutes{1569600},ts::catalog::ServerGroupId{128}},
    };
};
}
