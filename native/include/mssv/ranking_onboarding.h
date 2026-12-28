// KBTS3AudioBot contributors. Licensed under OSL-3.0.
// Staged onboarding decisions. The session owner verifies identity, commits
// the record, and executes authorized side effects; no direct server sends.
#pragma once
#include "mssv/ranking_policy.h"
namespace mssv::ranking {
enum class SetupStep : std::int32_t {welcome,language,rules,ranking,channel,completed};
inline std::optional<std::string> onboarding_language(std::string_view code) {
    if(code.size()!=2)return {};
    std::string result;
    for(char c:code) {
        if(c>='A'&&c<='Z')c=static_cast<char>(c+32);
        if(c<'a'||c>'z')return {};
        result+=c;
    }
    return result;
}
inline bool onboarding_identity(const TSUser& user,const RankingClient& client) {
    return client.full&&client.id.value&&client.database_id.value&&client.uid.valid()&&
        user.UserID==client.uid&&user.ClientID==client.id;
}
inline bool onboarding_equal(std::string_view a,std::string_view b) {
    if(a.size()!=b.size())return false;
    auto fold=[](unsigned char c){return c>='A'&&c<='Z'?c+32:c;};
    for(std::size_t i=0;i<a.size();++i)if(fold(a[i])!=fold(b[i]))return false;
    return true;
}
inline std::optional<bool> onboarding_answer(std::string_view answer,std::string_view yes,std::string_view no) {
    if(answer.empty()||yes.empty()||no.empty()||answer.size()>256||yes.size()>256||no.size()>256||
       onboarding_equal(yes,no)||!native_utf8_to_utf16(answer))return {};
    if(onboarding_equal(answer,yes))return true;
    if(onboarding_equal(answer,no))return false;
    return {};
}
struct OnboardingDecision {
    TSUser next;
    std::vector<std::string_view> message_keys;
    bool changed=false,grant_member=false,propose_channel=false;
};
inline std::optional<OnboardingDecision> onboarding_step(const TSUser& user,
    const RankingClient& client,std::string_view message,std::string_view yes,std::string_view no,
    std::int64_t now,const Constants& conf) {
    if(!conf.onboarding_enabled||!onboarding_identity(user,client)||is_bot(client,conf)||
       user.SetupStep<0||user.SetupStep>5||now<0||now>max_datetime_ticks||
       message.size()>4096||!native_utf8_to_utf16(message))return {};
    OnboardingDecision out{user,{},false,false,false};
    if(user.SkipSetup||user.SetupDone)return out;
    auto advance=[&](SetupStep step){out.next.SetupStep=static_cast<std::int32_t>(step);out.changed=true;};
    auto answer=onboarding_answer(message,yes,no);
    switch(static_cast<SetupStep>(user.SetupStep)) {
        case SetupStep::welcome:
            out.message_keys={"welcomeMessage","whatIsYourLanguage","skipSetup"};
            advance(SetupStep::language);
            break;
        case SetupStep::language:
            if(auto code=onboarding_language(message)) {
                out.next.CountryCode=*code;
                out.message_keys={"acceptRules"};
                advance(SetupStep::rules);
            } else out.message_keys={"notValidCountryCode","whatIsYourLanguage"};
            break;
        case SetupStep::rules:
            if(!answer)out.message_keys={"acceptRules","onlyYesOrNo"};
            else if(!*answer) {
                // Refusal must not grant membership or complete onboarding.
                out.next.AcceptedRules=false;out.changed=true;
                out.message_keys={"acceptRules"};
            } else {
                out.next.AcceptedRules=true;
                out.message_keys={"rankingDisabled"};
                advance(SetupStep::ranking);
            }
            break;
        case SetupStep::ranking:
            if(!user.AcceptedRules)return {};
            if(!answer)out.message_keys={"rankingDisabled","onlyYesOrNo"};
            else {
                out.next.RankingEnabled=*answer;
                out.message_keys={"yourOwnChannel"};
                advance(SetupStep::channel);
            }
            break;
        case SetupStep::channel:
            if(!user.AcceptedRules)return {};
            if(!answer)out.message_keys={"yourOwnChannel","onlyYesOrNo"};
            else {
                out.next.WantsOwnChannel=*answer;
                out.next.SetupDone=true;out.next.SkipSetup=false;out.next.SetupDate=now;
                advance(SetupStep::completed);
                out.grant_member=conf.member_group.value!=0&&!has_group(client,conf.member_group);
                if(*answer&&!user.ChannelID.value&&!user.ChannelIDInt) {
                    auto minutes=conf.time_to_allow_channel_creation.count();
                    if(minutes<0||minutes>std::numeric_limits<std::int64_t>::max()/ticks_per_minute)return {};
                    out.propose_channel=user.OnlineTime>=minutes*ticks_per_minute;
                    if(!out.propose_channel)out.message_keys.push_back("notEnoughTime");
                }
                out.message_keys.push_back("setupComplete");
            }
            break;
        case SetupStep::completed:break;
    }
    return out;
}
enum class ProfileCommand {skip,restart,language,toggle_status};
inline std::optional<TSUser> onboarding_profile_change(const TSUser& user,
    const RankingClient& client,ProfileCommand command,std::string_view argument,std::int64_t now) {
    if(!onboarding_identity(user,client)||now<0||now>max_datetime_ticks)return {};
    auto next=user;
    switch(command) {
        case ProfileCommand::skip:
            if(user.SetupDone)return {};
            next.SkipSetup=true;
            next.CountryCode=onboarding_language(client.country).value_or("en");
            break;
        case ProfileCommand::restart:
            if(user.ChannelID.value||user.ChannelIDInt)return {};
            next.SetupDate=now;next.SetupStep=0;next.SetupDone=false;
            next.SkipSetup=false;next.AcceptedRules=false;
            break;
        case ProfileCommand::language:{
            auto code=onboarding_language(argument);
            if(!code)return {};
            next.CountryCode=*code;break;
        }
        case ProfileCommand::toggle_status:
            next.DailyStatusEnabled=!user.DailyStatusEnabled;break;
        default:return {};
    }
    return next;
}
struct CreditTransfer {TSUser sender,recipient;};
// Staging only. The caller must commit both records atomically with a
// revision check, never two independent repository updates.
inline std::optional<CreditTransfer> stage_credit_transfer(const TSUser& sender,
    const RankingClient& actor,const TSUser& recipient,float amount) {
    if(!onboarding_identity(sender,actor)||!recipient.UserID.valid()||
       sender.UserID==recipient.UserID||!std::isfinite(amount)||amount<=0||
       !std::isfinite(sender.Score)||!std::isfinite(recipient.Score)||
       sender.Score<amount||recipient.Score<0)return {};
    CreditTransfer result{sender,recipient};
    result.sender.Score-=amount;
    result.recipient.Score+=amount;
    if(!std::isfinite(result.recipient.Score)||result.sender.Score>=sender.Score||
       result.recipient.Score<=recipient.Score)return {};
    // Reject transfers whose float rounding creates/destroys material credit.
    const auto debit=static_cast<double>(sender.Score)-result.sender.Score;
    const auto credit=static_cast<double>(result.recipient.Score)-recipient.Score;
    if(debit!=credit)return {};
    return result;
}
inline std::optional<TSUser> stage_admin_credit(const TSUser& target,const RankingClient& actor,
    float amount,const Constants& conf,bool command_authorized) {
    if(!command_authorized||!actor.full||!actor.uid.valid()||!conf.admin_group.value||
       !has_group(actor,conf.admin_group)||!target.UserID.valid()||
       !std::isfinite(amount)||amount<=0||!std::isfinite(target.Score)||target.Score<0)return {};
    auto next=target;
    next.Score+=amount;
    if(!std::isfinite(next.Score)||next.Score<=target.Score)return {};
    return next;
}
} // namespace mssv::ranking
