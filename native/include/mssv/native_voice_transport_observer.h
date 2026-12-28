// Licensed under OSL-3.0. Opt-in receive adapter for the real shared
// connection poll path. No default listener, recording or consent grant.
#pragma once
#include "mssv/ts_owned_connection.h"
#include "mssv/native_voice_receive_owner.h"
namespace mssv::ts {
class NativeVoiceTransportObserver final:public AuthenticatedVoiceObserver {
    std::shared_ptr<NativeVoiceReceiveOwner> owner_;
    std::unique_ptr<ConnectionVoiceBinding> binding_;
    VoicePeer peer_{};
    std::uint64_t attempt_=0;
public:
    // One owner per connection lifetime; no sharing across unrelated
    // transport instances that can independently reuse attempt numbers.
    explicit NativeVoiceTransportObserver(std::shared_ptr<NativeVoiceReceiveOwner> owner):owner_(std::move(owner)){}
    ~NativeVoiceTransportObserver()override{close();}
    bool begin(std::uint64_t attempt,const sockaddr* peer,socklen_t size,std::uint64_t now)noexcept override{
        if(binding_||!owner_)return false;
        auto selected=VoicePeer::from_sockaddr(peer,size);if(!selected)return false;
        try{
            auto next=std::make_unique<ConnectionVoiceBinding>(attempt,*selected);
            if(!next->attach(owner_,now))return false;
            binding_=std::move(next);attempt_=attempt;peer_=*selected;return true;
        }catch(...){return false;}
    }
    // Call only from trusted channel visibility/consent lifecycle, never
    // as a consequence of incoming audio or a user-supplied sender ID.
    bool add_sender(std::uint64_t attempt,std::uint16_t sender,std::uint64_t now){
        return binding_&&attempt==attempt_&&owner_->add_sender(attempt,sender,now);
    }
    bool sender_left(std::uint64_t attempt,std::uint16_t sender){
        return binding_&&attempt==attempt_&&binding_->sender_left(sender);
    }
    void receive(Sequence outer,const IncomingVoiceView& view,std::span<const std::uint8_t> payload,
        std::uint64_t now)noexcept override{
        if(!binding_)return;
        try{
            (void)binding_->receive(peer_,VoicePacketProtection::authenticated,view.whisper,outer,payload,now);
        }catch(...){close();}
    }
    void close()noexcept override{
        if(binding_){binding_->close();binding_.reset();}
        attempt_=0;peer_={};
    }
};
}
