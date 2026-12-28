// Licensed under the Open Software License v. 3.0.
#pragma once
#include <cstdint>
namespace mssv::ts::catalog {
struct Limits {
    int MaxSizeChannelName=40;
    int MaxSizeVirtualserverName=64;
    int MaxSizeClientNicknameSdk=64;
    int MinSizeClientNicknameSdk=3;
    int MaxSizeReasonMessage=80;
    int MaxSizeTextMessage=1024;
    int MaxSizeChannelTopic=255;
    int MaxSizeChannelDescription=8192;
    int MaxSizeVirtualserverWelcomeMessage=1024;
    int MaxSizeClientNickname=30;
    int MinSizeClientNickname=3;
    int MaxSizeAwayMessage=80;
    int MaxSizeGroupName=30;
    int MaxSizeTalkRequestMessage=50;
    int MaxSizeComplainMessage=200;
    int MaxSizeClientDescription=200;
    int MaxSizeHostMessage=200;
    int MaxSizeHostbuttonTooltip=50;
    int MaxSizepokeMessage=100;
    int MaxSizeOfflineMessage=4096;
    int MaxSizeOfflineMessageSubject=200;
    int MaxSizePluginCommand=1024 * 8;
    int MaxSizeVirtualserverHostbannerGfxUrl=2000;
    [[nodiscard]] static constexpr Limits for_build(std::uint64_t build) noexcept {
        Limits result;if(build>=1558938729ULL)result.MaxSizeTextMessage=8192;return result;
    }
};
}
