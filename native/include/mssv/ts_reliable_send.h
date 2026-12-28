// Licensed under the Open Software License v. 3.0.
#ifndef MSSV_TS_RELIABLE_SEND_H
#define MSSV_TS_RELIABLE_SEND_H
#include "mssv/ts_session_send.h"
#include "mssv/ts_retransmit.h"

namespace mssv::ts {
enum class WireSend { accepted, would_block, fatal };
using WireSendFunction=WireSend(*)(void*,std::span<const std::uint8_t>) noexcept;
enum class ReliablePoll { idle, wait, sent, blocked, failed };
enum class VoiceStageStatus { staged,not_ready,busy,rejected,failed };

// Experimental owner for the normal authenticated command lane and outgoing ACKs.
// The synchronous transport callback must neither reenter nor retain bytes.
// All operations serialized, all times monotonic. Peer trust and session
// keys come from the handshake owner. No UDP or automatic background work.
// Incoming ACK-low is intentionally excluded; outgoing ACK-low is explicit.
template<std::size_t Capacity=128>
class ReliableCommandSender final {
    using Queue=RetransmitQueue<Capacity>;
public:
    explicit ReliableCommandSender(bool adaptive=false) noexcept :queue_(adaptive){}
    ReliableCommandSender(const ReliableCommandSender&)=delete;
    ReliableCommandSender& operator=(const ReliableCommandSender&)=delete;
    void reset() noexcept {sender_.reset();queue_.reset();pending_since_=0;seen_=false;last_now_=0;sent_ping_.reset();}
    [[nodiscard]] bool ready() const noexcept {return sender_.ready();}
    [[nodiscard]] std::size_t outstanding() const noexcept {return queue_.count();}
    [[nodiscard]] bool initialize(Direction direction,SendStart start,
        std::span<const std::uint8_t> alpha,std::span<const std::uint8_t> beta,
        std::span<const std::uint8_t> shared,std::uint16_t initial_ack_committed=false) noexcept
    {
        if(ready())return false;
        reset();
        return sender_.initialize(direction,start,alpha,beta,shared,initial_ack_committed);
    }
    [[nodiscard]] CommandIoSchedule schedule(std::uint64_t now) const noexcept
    {
        auto out=queue_.schedule(now);
        if(sender_.pending()){
            out.write_interest=true;
            out.include_deadline(pending_since_+Queue::timeout_ms);
        }
        return out;
    }
    [[nodiscard]] bool has_pending() const noexcept {return sender_.pending().has_value();}
    // Serialized track boundary: leave pending commands, ACKs and retransmits
    // untouched. Success means no staged voice remains, not remote delivery.
    [[nodiscard]] bool discard_staged_voice(std::uint64_t now) noexcept
    {
        if(!ready()||!observe(now))return false;
        if(sender_.discard_staged_voice())pending_since_=0;
        return true;
    }
    [[nodiscard]] std::optional<Sequence> sent_ping() const noexcept {return sent_ping_;}
    [[nodiscard]] std::optional<DatagramView> incoming_control(
        std::span<const std::uint8_t> raw) const noexcept {return sender_.incoming_control(raw);}
    // Explicit normal C2S audio uses the same serialized sender and
    // pending slot; voice is never inserted into the retransmit queue.
    [[nodiscard]] bool stage_voice(std::uint16_t client_id,VoiceCodec codec,
        std::span<const std::uint8_t> audio,std::uint64_t now) noexcept
    {
        if(!ready()||!observe(now)||has_pending())return false;
        if(!sender_.stage_voice(client_id,codec,audio)){
            if(!sender_.ready())reset();
            return false;
        }
        pending_since_=now;return true;
    }
    [[nodiscard]] bool stage_whisper(std::uint16_t client_id,VoiceCodec codec,
        std::span<const std::uint64_t> channels,std::span<const std::uint16_t> clients,
        std::span<const std::uint8_t> audio,std::uint64_t now) noexcept
    {
        if(!ready()||!observe(now)||has_pending())return false;
        if(!sender_.stage_whisper(client_id,codec,channels,clients,audio)){
            if(!sender_.ready())reset();
            return false;
        }
        pending_since_=now;return true;
    }
    [[nodiscard]] bool stage_group_whisper(std::uint16_t client_id,VoiceCodec codec,
        WhisperGroupType type,WhisperGroupTarget target,std::uint64_t target_id,
        std::span<const std::uint8_t> audio,std::uint64_t now) noexcept
    {
        if(!ready()||!observe(now)||has_pending())return false;
        if(!sender_.stage_group_whisper(client_id,codec,type,target,target_id,audio)){
            if(!sender_.ready())reset();
            return false;
        }
        pending_since_=now;return true;
    }
    [[nodiscard]] bool stage_ping(std::uint16_t client_id,std::uint64_t now) noexcept
    {
        if(!ready()||!observe(now)||has_pending())return false;
        if(!sender_.stage_ping(client_id)){if(!sender_.ready())reset();return false;}
        pending_since_=now;return true;
    }
    [[nodiscard]] bool stage_pong(std::uint16_t client_id,const DatagramView& ping,
        std::uint64_t now) noexcept
    {
        if(!ready()||!observe(now)||has_pending())return false;
        if(!sender_.stage_pong(client_id,ping)){if(!sender_.ready())reset();return false;}
        pending_since_=now;return true;
    }
    // Reserve capacity before sealing. A single unsent staged command owns
    // the remaining slot until transport accepts it. A blocked send never
    // starts the retransmission timer, but has its own absolute deadline.
    [[nodiscard]] bool stage(std::uint8_t flags,std::uint16_t client_id,
        std::span<const std::uint8_t> payload,std::uint64_t now) noexcept
    {
        if(!ready()||!observe(now))return false;
        if(sender_.pending()||outstanding()==Capacity)return false;
        if(!sender_.stage(Type::command,flags,client_id,payload)){
            if(!sender_.ready())reset();
            return false;
        }
        const auto packet=sender_.pending();
        // Wire ACK carries only a 16-bit command ID. Until a verified
        // cross-generation ACK policy exists, refuse command ID reuse.
        if(!packet||packet->sequence.generation!=0){reset();return false;}
        pending_since_=now;return true;
    }

    // Stage an ACK only for an authenticated admitted command fragment
    // or a verified duplicate. The owner chooses the active client ID,
    // handles endpoint/epoch/phase and bounds ACK requests. No ACK of ACK.
    // Normal ACK is EAX; ACK-low uses the legacy cleartext prefix.
    // Both reuse this session's counters, never retransmit in the queue.
    [[nodiscard]] bool stage_receive_ack(Type ack_type,std::uint16_t client_id,
        std::uint16_t acknowledged_id,std::uint64_t now) noexcept
    {
        if(ack_type!=Type::ack&&ack_type!=Type::ack_low)return false;
        if(!ready()||!observe(now)||sender_.pending())return false;
        const auto payload=encode_ack(acknowledged_id);
        const bool ok=ack_type==Type::ack?
            sender_.stage(Type::ack,0,client_id,payload):
            sender_.stage_ack_low(client_id,acknowledged_id);
        if(!ok){if(!sender_.ready())reset();return false;}
        pending_since_=now;return true;
    }
    // Service at most one datagram per call. Older due retransmissions
    // take priority; no deadline is moved on would-block.
    [[nodiscard]] ReliablePoll poll(std::uint64_t now,WireSendFunction send,void* context) noexcept
    {
        sent_ping_.reset();
        if(!ready()||!send||!observe(now))return ReliablePoll::failed;
        const auto decision=queue_.poll(now);
        if(decision.action==Queue::Action::timeout||decision.action==Queue::Action::invalid_time){
            reset();return ReliablePoll::failed;
        }
        const auto packet=sender_.pending();
        if(packet&&now-pending_since_>=Queue::timeout_ms){reset();return ReliablePoll::failed;}
        if(decision.action==Queue::Action::resend){
            const auto sent=send(context,decision.bytes);
            if(sent==WireSend::would_block)return ReliablePoll::blocked;
            if(sent!=WireSend::accepted||!queue_.mark_sent(decision.key,now)){
                reset();return ReliablePoll::failed;
            }
            return ReliablePoll::sent;
        }
        if(!packet)return decision.action==Queue::Action::wait?ReliablePoll::wait:ReliablePoll::idle;
        const auto sent=send(context,packet->wire);
        if(sent==WireSend::would_block)return ReliablePoll::blocked;
        if(sent!=WireSend::accepted){reset();return ReliablePoll::failed;}
        // Capacity reserved by stage; serialized non-reentrant send means
        // no other producer can insert. A post-send inconsistency is fatal.
        if(packet->header.type==Type::command&&
            queue_.insert({Type::command,packet->sequence.id},packet->wire,now)!=Queue::Insert::accepted){
            reset();return ReliablePoll::failed;
        }
        const auto ping=packet->header.type==Type::ping?std::optional<Sequence>{packet->sequence}:std::nullopt;
        if(!sender_.mark_sent()){reset();return ReliablePoll::failed;}
        sent_ping_=ping;
        return ReliablePoll::sent;
    }
    // Call ONLY from the fresh EAX-authenticated normal ACK admission
    // path. Never from fake-signature ACK-low, bootstrap, or parsed wire.
    // Unknown ACK is ignored; caller owns replay commit and idle policy.
    [[nodiscard]] bool acknowledge_authenticated(const OpenedPacket& packet,
        std::span<const std::uint8_t> plaintext,std::uint64_t now) noexcept
    {
        if(!ready()||!observe(now))return false;
        if(packet.header.type!=Type::ack||packet.header.has(Flag::unencrypted)||
            packet.size!=2||plaintext.size()!=2)return false;
        return queue_.acknowledge(Type::ack,read_be16(plaintext.data()),now);
    }
private:
    bool observe(std::uint64_t now) noexcept
    {
        if((seen_&&now<last_now_)||now>std::numeric_limits<std::uint64_t>::max()-Queue::timeout_ms){
            reset();return false;
        }
        seen_=true;last_now_=now;return true;
    }
    SessionSender sender_;
    Queue queue_;
    std::uint64_t pending_since_=0,last_now_=0;
    bool seen_=false;
    std::optional<Sequence> sent_ping_;
};
} // namespace mssv::ts
#endif
