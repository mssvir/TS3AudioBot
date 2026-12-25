// Licensed under OSL-3.0.
#pragma once
#include "mssv/ts_voice_payload.h"
#include "mssv/ts_voice_mix_abi.h"
#include <array>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <cstring>
#include <netinet/in.h>
#include <sys/socket.h>
namespace mssv::ts {
// Value snapshot of an IPv4/IPv6 endpoint, including IPv6 scope.
// Not an authenticated identity.
struct VoicePeer {
    std::array<std::uint8_t,16> address{};
    std::uint32_t scope=0;
    std::uint16_t port=0;
    bool ipv6=false;
    bool operator==(const VoicePeer&)const=default;
    bool valid()const noexcept{
        if(!port)return false;
        if(ipv6)return true;
        if(scope)return false;
        for(std::size_t i=4;i<address.size();++i)if(address[i])return false;
        return true;
    }
    static std::optional<VoicePeer> from_sockaddr(const sockaddr* a,socklen_t size)noexcept{
        if(!a||size<sizeof(sa_family_t))return {};
        VoicePeer p;
        if(a->sa_family==AF_INET&&size==sizeof(sockaddr_in)){
            sockaddr_in v{};std::memcpy(&v,a,sizeof(v));
            std::memcpy(p.address.data(),&v.sin_addr,4);p.port=ntohs(v.sin_port);
        }else if(a->sa_family==AF_INET6&&size==sizeof(sockaddr_in6)){
            sockaddr_in6 v{};std::memcpy(&v,a,sizeof(v));
            std::memcpy(p.address.data(),&v.sin6_addr,16);p.port=ntohs(v.sin6_port);p.ipv6=true;p.scope=v.sin6_scope_id;
        }else return {};
        return p.valid()?std::optional<VoicePeer>{p}:std::nullopt;
    }
};
class VoiceReceiveAdmission {
public:
    enum class Result {accepted,stale,endpoint,unauthenticated,replay,invalid,unsupported,unknown_sender,rate_limited};
private:
    struct Lane {bool seen=false;std::uint64_t last=0;};
    struct Slot {std::uint16_t sender=0;std::uint64_t credit=0,last=0;};
    std::array<Slot,MSSV_VOICE_MIX_SENDERS> slots_{};
    std::array<Lane,4> lanes_{};
    std::uint32_t rate_;
    std::uint64_t capacity_;
    bool allow_cleartext_,active_=false;
    VoicePeer peer_{};
    std::uint64_t epoch_=0,last_=0;
public:
    explicit VoiceReceiveAdmission(std::uint32_t rate,std::uint32_t burst,bool allow_cleartext=false)
        :rate_(rate),capacity_(1000ULL*burst),allow_cleartext_(allow_cleartext){
        if(!rate||rate>1000||!burst||burst>1000)throw std::invalid_argument("voice admission rate/burst");
    }
    bool current(std::uint64_t epoch)const noexcept{return active_&&epoch==epoch_;}
    bool begin(std::uint64_t epoch,VoicePeer peer,std::uint64_t now)noexcept{
        if(active_||!epoch||epoch<=epoch_||!peer.valid())return false;
        slots_={};lanes_={};peer_=peer;epoch_=epoch;last_=now;active_=true;return true;
    }
    bool close(std::uint64_t epoch)noexcept{
        if(!current(epoch))return false;
        active_=false;peer_={};slots_={};lanes_={};return true;
    }
    // Trusted explicit visibility/consent only. Repeated notifications
    // must not refill the budget. Unknown packets never allocate a codec.
    bool add_sender(std::uint64_t epoch,std::uint16_t sender,std::uint64_t now)noexcept{
        if(!current(epoch)||!sender||now<last_)return false;
        last_=now;Slot* free=nullptr;
        for(auto& slot:slots_){
            if(slot.sender==sender)return true;
            if(!slot.sender&&!free)free=&slot;
        }
        if(!free)return false;
        *free={sender,capacity_,now};return true;
    }
    bool remove_sender(std::uint64_t epoch,std::uint16_t sender)noexcept{
        if(!current(epoch)||!sender)return false;
        for(auto& slot:slots_)if(slot.sender==sender){slot={};return true;}
        return false;
    }
    Result admit(std::uint64_t epoch,const VoicePeer& peer,VoicePacketProtection protection,
        bool whisper,Sequence sequence,std::span<const std::uint8_t> payload,std::uint64_t now)noexcept{
        if(!current(epoch))return Result::stale;
        if(peer!=peer_)return Result::endpoint;
        const bool authenticated=protection==VoicePacketProtection::authenticated;
        if(!authenticated&&(protection!=VoicePacketProtection::cleartext||!allow_cleartext_))return Result::unauthenticated;
        if(now<last_)return Result::invalid;
        last_=now;
        auto& lane=lanes_[(authenticated?0u:2u)+(whisper?1u:0u)];
        const auto seq=(static_cast<std::uint64_t>(sequence.generation)<<16)|sequence.id;
        if(lane.seen&&seq<=lane.last)return Result::replay;
        lane={true,seq};
        if(payload.size()<6||payload.size()>inbound_voice_payload_limit)return Result::invalid;
        auto sender=read_be16(payload.data()+2);if(!sender)return Result::invalid;
        if(payload[4]!=4&&payload[4]!=5)return Result::unsupported;
        for(auto& slot:slots_)if(slot.sender==sender){
            const auto missing=capacity_-slot.credit;
            const auto elapsed=now-slot.last;
            slot.credit+=elapsed>=(missing+rate_-1)/rate_?missing:elapsed*rate_;
            slot.last=now;
            if(slot.credit<1000)return Result::rate_limited;
            slot.credit-=1000;return Result::accepted;
        }
        return Result::unknown_sender;
    }
};
// Directly linked mix ownership. The entire admission/codec operation
// is serialized with sender retirement. No callbacks, recording, implicit
// subscription, or trust upgrade for legacy cleartext.
class NativeVoiceReceiveOwner {
    using Handle=std::unique_ptr<mssv_voice_mix,decltype(&mssv_voice_mix_destroy)>;
    std::mutex gate_;
    VoiceReceiveAdmission admission_;
    Handle mix_{nullptr,&mssv_voice_mix_destroy};
    std::uint64_t epoch_=0,last_=0;
    bool active_=false;
    bool current(std::uint64_t epoch)const noexcept{return mix_&&active_&&epoch==epoch_;}
    void invalidate()noexcept{(void)admission_.close(epoch_);active_=false;mix_.reset();}
public:
    using A=VoiceReceiveAdmission::Result;
    struct Push {A admission;std::int32_t native_status;};
    struct Read {std::int32_t status;std::uint32_t size=0;};
    explicit NativeVoiceReceiveOwner(std::uint32_t rate,std::uint32_t burst,bool allow_cleartext=false)
        :admission_(rate,burst,allow_cleartext){
        mssv_voice_mix* raw=nullptr;
        auto r=mssv_voice_mix_create(&raw);mix_.reset(raw);
        if(r!=MSSV_VOICE_MIX_OK)mix_.reset();
    }
    bool begin(std::uint64_t epoch,const VoicePeer& peer,std::uint64_t now){
        std::lock_guard lock(gate_);
        if(!mix_||active_||!admission_.begin(epoch,peer,now))return false;
        epoch_=epoch;last_=now;
        if(mssv_voice_mix_begin(mix_.get(),epoch)!=MSSV_VOICE_MIX_OK){invalidate();return false;}
        active_=true;return true;
    }
    bool add_sender(std::uint64_t epoch,std::uint16_t sender,std::uint64_t now){
        std::lock_guard lock(gate_);
        if(!current(epoch)||now<last_)return false;
        last_=now;return admission_.add_sender(epoch,sender,now);
    }
    Push push(std::uint64_t epoch,const VoicePeer& peer,VoicePacketProtection protection,bool whisper,
        Sequence sequence,std::span<const std::uint8_t> payload,std::uint64_t now){
        std::lock_guard lock(gate_);
        if(!current(epoch))return {A::stale,MSSV_VOICE_MIX_STALE};
        if(now<last_)return {A::invalid,MSSV_VOICE_MIX_INVALID};
        last_=now;
        auto r=admission_.admit(epoch,peer,protection,whisper,sequence,payload,now);
        if(r!=A::accepted)return {r,MSSV_VOICE_MIX_INVALID};
        auto status=mssv_voice_mix_push(mix_.get(),epoch,whisper?1u:0u,payload.data(),
            static_cast<std::uint32_t>(payload.size()),now);
        if(status==MSSV_VOICE_MIX_STALE)invalidate();
        return {r,status};
    }
    bool remove_sender(std::uint64_t epoch,std::uint16_t sender){
        std::lock_guard lock(gate_);
        if(!current(epoch)||!admission_.remove_sender(epoch,sender))return false;
        auto s=mssv_voice_mix_remove(mix_.get(),epoch,sender);
        if(s==MSSV_VOICE_MIX_OK||s==MSSV_VOICE_MIX_ABSENT)return true;
        invalidate();return false;
    }
    Read pull(std::uint64_t epoch,std::span<std::uint8_t> pcm){
        std::lock_guard lock(gate_);
        if(!current(epoch))return {MSSV_VOICE_MIX_STALE};
        if(pcm.size()>MSSV_VOICE_MIX_READ_CAPACITY||pcm.size()%4)return {MSSV_VOICE_MIX_INVALID};
        std::uint32_t size=0;
        auto s=mssv_voice_mix_pull(mix_.get(),epoch,pcm.data(),static_cast<std::uint32_t>(pcm.size()),&size);
        if(size>pcm.size()||size%4||(s!=MSSV_VOICE_MIX_OK&&size)||s==MSSV_VOICE_MIX_STALE){
            invalidate();return {MSSV_VOICE_MIX_INVALID};
        }
        return {s,size};
    }
    Read expire(std::uint64_t epoch,std::uint64_t now,std::uint64_t idle){
        std::lock_guard lock(gate_);
        if(!current(epoch))return {MSSV_VOICE_MIX_STALE};
        if(!idle||now<last_)return {MSSV_VOICE_MIX_INVALID};
        last_=now;std::uint32_t count=0;
        auto s=mssv_voice_mix_expire(mix_.get(),epoch,now,idle,&count);
        return checked_count(s,count);
    }
    Read count(std::uint64_t epoch){
        std::lock_guard lock(gate_);
        if(!current(epoch))return {MSSV_VOICE_MIX_STALE};
        std::uint32_t count=0;auto s=mssv_voice_mix_count(mix_.get(),epoch,&count);
        return checked_count(s,count);
    }
    bool close(std::uint64_t epoch){
        std::lock_guard lock(gate_);
        if(!current(epoch))return false;
        (void)admission_.close(epoch);active_=false;
        if(mssv_voice_mix_close(mix_.get(),epoch)!=MSSV_VOICE_MIX_OK){invalidate();return false;}
        return true;
    }
private:
    Read checked_count(std::int32_t s,std::uint32_t count)noexcept{
        if(count>MSSV_VOICE_MIX_SENDERS||(s!=MSSV_VOICE_MIX_OK&&count)||s==MSSV_VOICE_MIX_STALE){
            invalidate();return {MSSV_VOICE_MIX_INVALID};
        }
        return {s,count};
    }
};
// Single-use binding for a trusted connection owner. Do not construct
// metadata from caller-supplied claims: sequence is the OUTER packet ID
// and verified generation, not the inner audio ID. The authenticated
// transport observer now supplies that tuple without a cleartext fallback.
class ConnectionVoiceBinding {
    std::mutex gate_;
    const std::uint64_t epoch_;
    const VoicePeer peer_;
    std::shared_ptr<NativeVoiceReceiveOwner> owner_;
    bool used_=false,closed_=false;
public:
    ConnectionVoiceBinding(std::uint64_t epoch,VoicePeer peer):epoch_(epoch),peer_(peer){}
    ~ConnectionVoiceBinding(){close();}
    bool attach(std::shared_ptr<NativeVoiceReceiveOwner> candidate,std::uint64_t now){
        std::lock_guard lock(gate_);
        if(closed_||used_||!candidate||!epoch_||!peer_.valid())return false;
        used_=true;
        if(!candidate->begin(epoch_,peer_,now))return false;
        owner_=std::move(candidate);return true;
    }
    NativeVoiceReceiveOwner::Push receive(const VoicePeer& source,VoicePacketProtection protection,bool whisper,
        Sequence sequence,std::span<const std::uint8_t> payload,std::uint64_t now){
        std::lock_guard lock(gate_);
        if(closed_||!owner_)return {VoiceReceiveAdmission::Result::stale,MSSV_VOICE_MIX_STALE};
        return owner_->push(epoch_,source,protection,whisper,sequence,payload,now);
    }
    bool sender_left(std::uint16_t sender){
        std::lock_guard lock(gate_);
        return !closed_&&owner_&&owner_->remove_sender(epoch_,sender);
    }
    void close()noexcept{
        std::lock_guard lock(gate_);
        closed_=true;
        if(owner_){(void)owner_->close(epoch_);owner_.reset();}
    }
};
}
