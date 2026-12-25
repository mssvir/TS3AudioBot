// Licensed under the Open Software License v. 3.0.
#ifndef MSSV_TS_COMMAND_RECEIVE_H
#define MSSV_TS_COMMAND_RECEIVE_H
#include "mssv/ts_session_receive.h"
#include "mssv/ts_command_assembly.h"
#include "mssv/ts_quicklz.h"
#include "mssv/ts_command_text.h"
#include "mssv/ts_voice_payload.h"

namespace mssv::ts {
struct CommandReceiveInput {
    ReceiveStatus status=ReceiveStatus::rejected;
    // Request for an ACK, not an actual send or authenticated ACK-low.
    std::optional<Type> ack_type;
    std::uint16_t ack_id=0;
    std::uint32_t ack_generation=0;
};
// Synchronous fresh ACK callback; payload is wiped on return.
using AuthenticatedAckSink=void(*)(void*,const OpenedPacket&,std::span<const std::uint8_t>) noexcept;
enum class CommandReceiveOutput { wait,ready,invalid,failed };
struct CommandReceiveMessage {
    CommandReceiveOutput status;
    std::size_t size=0;
};
// Compose S2C EAX verification, replay admission, ordered fragments and
// QuickLZ. No socket, ACK transmission, application dispatch or peer
// trust establishment. Caller filters endpoint/epoch/phase, serializes
// operations, owns scratch buffers and wipes plaintext after use.
class CommandReceiver final {
public:
    CommandReceiver()=default;
    CommandReceiver(const CommandReceiver&)=delete;
    CommandReceiver& operator=(const CommandReceiver&)=delete;
    [[nodiscard]] bool initialize(std::span<const std::uint8_t> alpha,
        std::span<const std::uint8_t> beta,std::span<const std::uint8_t> shared,
        std::uint16_t initial_ack_committed=false) noexcept
    {
        if(receiver_.ready()||failed_)return false;
        if(!receiver_.initialize(Direction::server_to_client,alpha,beta,shared))return false;
        // Move only the ordered lane, never mark public bootstrap input
        // as session-authenticated replay state.
        if(initial_ack_committed&&!normal_.skip_initial(initial_ack_committed)){reset();return false;}
        return true;
    }
    void reset() noexcept
    {
        receiver_.reset();normal_.reset();low_.reset();failed_=false;
    }
    [[nodiscard]] bool ready() const noexcept {return receiver_.ready()&&!failed_;}
    [[nodiscard]] bool command_actionable(Type type) const noexcept
    {
        return ready()&&(type==Type::command?normal_.actionable():
            type==Type::command_low&&low_.actionable());
    }
    [[nodiscard]] CommandReceiveInput receive(std::span<const std::uint8_t> raw,
        std::span<std::uint8_t> scratch) noexcept
    {
        if(!ready())return {};
        const auto view=parse_datagram(Direction::server_to_client,raw);
        if(!view||!lane(view->header.type)||view->header.has(Flag::unencrypted))return {};
        const auto result=receiver_.receive_bounded(raw,scratch,127,127,admit,this);
        CommandReceiveInput out{result.status,{},0};
        // Only a fresh admitted fragment or authenticated replay of a
        // previously admitted fragment earns an ACK request. No ACK for
        // rejected, outside-window or too-old packets.
        if(result.packet&&(result.status==ReceiveStatus::admitted||
            result.status==ReceiveStatus::authenticated_duplicate)){
            out.ack_type=result.packet->header.type==Type::command?Type::ack:Type::ack_low;
            out.ack_id=result.packet->header.packet_id;
            out.ack_generation=result.packet->generation;
        }
        return out;
    }

    // Voice is never queued or acknowledged as a command. An encrypted
    // packet uses the session receiver's existing voice replay lane.
    [[nodiscard]] bool receive_voice(std::span<const std::uint8_t> raw,
        std::span<std::uint8_t> scratch,IncomingVoiceSink sink) noexcept
    {
        if(!ready()||!sink.enabled())return false;
        const auto packet=parse_datagram(Direction::server_to_client,raw);
        if(!packet||(packet->header.type!=Type::voice&&
            !(sink.authenticated&&packet->header.type==Type::voice_whisper))||
            packet->header.has(Flag::compressed)||packet->header.has(Flag::fragmented))return false;
        if(packet->header.has(Flag::unencrypted)){
            if(sink.authenticated||!sink.consume||!sink.allow_cleartext)return false;
            const auto checked=receiver_.cleartext_voice(raw);
            if(!checked)return false;
            const auto voice=parse_incoming_voice(Type::voice,checked->payload);
            return voice&&voice->sender_id&&sink.consume(sink.context,*voice,VoicePacketProtection::cleartext);
        }
        const auto admit=[](void* context,const OpenedPacket& opened,
            std::span<const std::uint8_t> payload) noexcept
        {
            const auto& observer=*static_cast<const IncomingVoiceSink*>(context);
            const auto voice=parse_incoming_voice(opened.header.type,payload);
            if(observer.authenticated){
                // No replay of a previously authenticated but unconsented,
                // malformed or rate-limited packet after a policy change.
                if(voice&&voice->sender_id)observer.authenticated(observer.context,
                    {opened.header.packet_id,opened.generation},*voice,payload);
                return true;
            }
            return voice&&voice->sender_id&&observer.consume&&
                observer.consume(observer.context,*voice,VoicePacketProtection::authenticated);
        };
        return receiver_.receive_bounded(raw,scratch,127,127,admit,&sink).status==ReceiveStatus::admitted;
    }

    // Share the authenticated session receiver's ACK replay lane.
    // Well-formed unknown ACKs are also consumed, never replayable
    // later when a command with that ID becomes outstanding.
    [[nodiscard]] SessionReceiveResult receive_normal_ack(
        std::span<const std::uint8_t> raw,std::span<std::uint8_t> scratch,
        AuthenticatedAckSink sink,void* context) noexcept
    {
        if(!ready()||!sink)return {};
        const auto view=parse_datagram(Direction::server_to_client,raw);
        if(!view||view->header.type!=Type::ack||view->header.has(Flag::unencrypted)||
            view->payload.size()!=2)return {};
        struct Admission {
            AuthenticatedAckSink sink;
            void* context;
            static bool invoke(void* opaque,const OpenedPacket& packet,
                std::span<const std::uint8_t> payload) noexcept
            {
                auto& self=*static_cast<Admission*>(opaque);
                if(packet.header.type!=Type::ack||packet.size!=2||payload.size()!=2)return false;
                self.sink(self.context,packet,payload);return true;
            }
        } gate{sink,context};
        return receiver_.receive_bounded(raw,scratch,127,127,Admission::invoke,&gate);
    }
    // Require full command text and fragment buffers before consuming
    // any message. On malformed compression latch failure; partially
    // written scratch/output are not valid. Buffers must not overlap.
    [[nodiscard]] CommandReceiveMessage take(Type type,
        std::span<std::uint8_t> assembled,std::span<std::uint8_t> text) noexcept
    {
        if(!ready())return {CommandReceiveOutput::failed};
        auto* queue=lane(type);
        if(!queue||assembled.size()<CommandAssembly::message_capacity||
            text.size()<command_text_limit||
            byte_spans_overlap(assembled.first(CommandAssembly::message_capacity),
                text.first(command_text_limit)))return {CommandReceiveOutput::invalid};
        const auto message=queue->take(assembled);
        if(message.state==CommandAssembly::Output::wait)return {CommandReceiveOutput::wait};
        if(message.state!=CommandAssembly::Output::ready)return fail();
        std::size_t size=message.size;
        if(message.compressed){
            const auto result=QuickLzDecoder::decode(assembled.first(size),text.first(command_text_limit));
            if(result.status!=QuickLzDecoder::Status::ok)return fail();
            size=result.size;
        }else{
            if(size>command_text_limit)return fail();
            std::copy_n(assembled.begin(),size,text.begin());
        }
        // TeaSpeak may append a single wire terminator. Normalize only
        // after successful authentication, assembly and decompression.
        if(size&&text[size-1]==0)--size;
        const std::string_view wire(reinterpret_cast<const char*>(text.data()),size);
        if(wire.find('\0')!=std::string_view::npos||!valid_command_utf8(wire))return fail();
        return {CommandReceiveOutput::ready,size};
    }
private:
    [[nodiscard]] CommandAssembly* lane(Type type) noexcept
    {
        if(type==Type::command)return &normal_;
        if(type==Type::command_low)return &low_;
        return nullptr;
    }
    static bool admit(void* context,const OpenedPacket& packet,
        std::span<const std::uint8_t> payload) noexcept
    {
        auto& self=*static_cast<CommandReceiver*>(context);
        auto* queue=self.lane(packet.header.type);
        if(!queue)return false;
        const auto result=queue->insert(packet.header,packet.generation,payload);
        return result.state==CommandAssembly::Input::accepted;
    }
    CommandReceiveMessage fail() noexcept
    {
        failed_=true;return {CommandReceiveOutput::failed};
    }
    SessionReceiver receiver_;
    CommandAssembly normal_{Type::command},low_{Type::command_low};
    bool failed_=false;
};
} // namespace mssv::ts
#endif
