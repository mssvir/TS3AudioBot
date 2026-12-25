// KBTS3AudioBot contributors. Licensed under OSL-3.0.
// Concrete serialized credit command service. Identity/rights callbacks must
// be supplied by the authenticated current session owner, not command text.
#pragma once
#include "mssv/ranking_onboarding.h"
#include "mssv/ranking_user_repository.h"
#include "mssv/ranking_commands.h"
#include <charconv>
namespace mssv::ranking {
enum class CreditOutcome {committed,invalid,denied,not_found,ambiguous,storage_error,uncertain};
struct CreditResult {
    CreditOutcome outcome;
    std::optional<float> actor_balance;
    std::optional<float> target_balance;
};
class RankingCreditModule final:public ICommandModule {
public:
    using Actor=std::function<std::optional<RankingClient>(const NativeClientCall&)>;
    using Reply=std::function<void(const NativeClientCall&,const CreditResult&)>;
private:
    NativeUserRepository& repo_;Constants conf_;Actor actor_;Reply reply_;
    static CreditResult error(CreditOutcome e){return {e,{},{}};}
    static CreditResult storage(NativeConfigIo e){
        return error(e==NativeConfigIo::uncertain?CreditOutcome::uncertain:CreditOutcome::storage_error);
    }
    static std::optional<float> amount(std::string_view text){
        if(text.empty()||text.size()>32)return {};
        float n=0;auto r=std::from_chars(text.data(),text.data()+text.size(),n);
        if(r.ec!=std::errc{}||r.ptr!=text.data()+text.size()||!std::isfinite(n)||n<=0)return {};
        return n;
    }
    static std::vector<std::string_view> parts(std::string_view text){
        std::vector<std::string_view> out;
        while(!text.empty()){
            auto start=text.find_first_not_of(' ');if(start==text.npos)break;text.remove_prefix(start);
            auto end=text.find(' ');out.push_back(text.substr(0,end));
            if(out.size()>3||end==text.npos)break;
            text.remove_prefix(end+1);
        }
        return out;
    }
public:
    RankingCreditModule(NativeUserRepository& repo,Constants conf,Actor actor,Reply reply)
        :repo_(repo),conf_(std::move(conf)),actor_(std::move(actor)),reply_(std::move(reply)){}
    // command_authorized is the registry owner's admitted right. Even then,
    // admin additions require actual server group membership. No async gap
    // between reading the authoritative balance and committing both records.
    CreditResult execute(const NativeClientCall& call,std::string_view command,bool command_authorized){
        if(!command_authorized||!actor_||!call.client_id||!call.database_id||!call.client_uid.valid())return error(CreditOutcome::denied);
        auto actor=actor_(call);
        if(!actor||!actor->full||actor->uid!=call.client_uid||actor->id!=*call.client_id||
            actor->database_id!=*call.database_id||!actor->id.value||!actor->database_id.value||
            is_bot(*actor,conf_))return error(CreditOutcome::denied);
        const bool self=command=="addcredit";
        const bool transfer=command=="sendcredit"||command=="sendcredits";
        if(!self&&!transfer&&command!="addusercredit")return error(CreditOutcome::invalid);
        if(!transfer&&(!conf_.admin_group.value||!has_group(*actor,conf_.admin_group)))return error(CreditOutcome::denied);
        auto raw=native_utf16_to_utf8(call.text_message);
        if(!raw||raw->size()>4096)return error(CreditOutcome::invalid);
        auto args=parts(*raw);
        if(args.size()!=(self?2u:3u)||!onboarding_equal(args[0],command))return error(CreditOutcome::invalid);
        auto value=amount(args[1]);if(!value)return error(CreditOutcome::invalid);
        auto revision=repo_.revision();auto all=repo_.get_all();
        if(!revision||!all)return error(CreditOutcome::storage_error);
        const TSUser* sender=nullptr;const TSUser* recipient=nullptr;
        for(const auto& row:*all){
            if(row.UserID==actor->uid){if(sender)return error(CreditOutcome::ambiguous);sender=&row;}
            if(!self&&row.Name==args[2]){
                if(recipient)return error(CreditOutcome::ambiguous);
                recipient=&row;
            }
        }
        if(!sender||(!self&&!recipient))return error(CreditOutcome::not_found);
        if(!onboarding_identity(*sender,*actor))return error(CreditOutcome::denied);
        if(self)recipient=sender;
        if(transfer){
            auto staged=stage_credit_transfer(*sender,*actor,*recipient,*value);
            if(!staged)return error(CreditOutcome::invalid);
            const std::array updates{staged->sender,staged->recipient};
            auto status=repo_.update_atomic(*revision,updates);
            if(status!=NativeConfigIo::ok)return storage(status);
            return {CreditOutcome::committed,staged->sender.Score,staged->recipient.Score};
        }
        auto staged=stage_admin_credit(*recipient,*actor,*value,conf_,true);
        if(!staged)return error(CreditOutcome::invalid);
        auto status=repo_.update_atomic(*revision,std::span(&*staged,1));
        if(status!=NativeConfigIo::ok)return storage(status);
        return {CreditOutcome::committed,recipient==sender?staged->Score:sender->Score,staged->Score};
    }
    bool register_commands(ICommandRegistry& registry)override{
        for(auto name:{"sendcredit","sendcredits","addcredit","addusercredit"}){
            if(!registry.register_command(name,[this,name](const NativeClientCall& call,Completion<bool> done){
                CreditResult result=error(CreditOutcome::storage_error);
                try{result=execute(call,name,true);}catch(...){}
                // Notification failures cannot roll back a committed balance.
                // No retry on uncertain persistence; completion reports failure.
                try{if(reply_)reply_(call,result);}catch(...){}
                done(result.outcome==CreditOutcome::committed);return true;
            }))return false;
        }
        return true;
    }
};
}
