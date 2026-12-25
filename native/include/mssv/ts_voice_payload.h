// Licensed under the Open Software License v. 3.0.
#ifndef MSSV_TS_VOICE_PAYLOAD_H
#define MSSV_TS_VOICE_PAYLOAD_H
#include "mssv/ts_packet.h"
#include <algorithm>
#include <limits>

namespace mssv::ts {
// C2S voice payloads from TsFullClient.SendAudio* and PacketHandler.
// The caller supplies the reserved wire packet ID; no independent counter.
// These functions encode payload only, not a MAC, header or authenticated
// packet. Disjoint audio/target/output buffers are required.
enum class VoiceCodec : std::uint8_t {
    speex_narrowband=0,speex_wideband=1,speex_ultrawideband=2,
    celt_mono=3,opus_voice=4,opus_music=5
};
enum class WhisperGroupType : std::uint8_t {
    server_group=0,channel_group=1,channel_commander=2,all_clients=3
};
enum class WhisperGroupTarget : std::uint8_t {
    all_channels=0,current_channel=1,parent_channel=2,all_parent_channels=3,
    channel_family=4,complete_channel_family=5,subchannels=6
};
inline constexpr std::size_t voice_payload_limit=
    normal_outgoing_limit-mac_size-header_size(Direction::client_to_server);
inline constexpr std::size_t whisper_payload_limit=
    receive_buffer_limit-mac_size-header_size(Direction::client_to_server);
[[nodiscard]] inline constexpr std::optional<std::size_t> whisper_audio_offset(
    std::size_t channels,std::size_t clients) noexcept
{
    constexpr auto max_targets=std::numeric_limits<std::uint8_t>::max();
    if(channels>max_targets||clients>max_targets||(channels==0&&clients==0))return std::nullopt;
    const auto offset=5+channels*8+clients*2;
    if(offset>=whisper_payload_limit)return std::nullopt;
    return offset;
}
namespace voice_detail {
inline constexpr bool valid_codec(VoiceCodec codec) noexcept
{
    return static_cast<unsigned>(codec)<=5; // Raw (127) is internal only.
}
inline void write64(std::uint8_t* out,std::uint64_t value) noexcept
{
    for(unsigned i=0;i<8;++i)out[i]=static_cast<std::uint8_t>(value>>(56-8*i));
}
inline void prefix(std::span<std::uint8_t> out,std::uint16_t id,VoiceCodec codec) noexcept
{
    write_be16(out.data(),id);out[2]=static_cast<std::uint8_t>(codec);
}
inline bool fits(VoiceCodec codec,std::span<const std::uint8_t> audio,
    std::size_t prefix_size,std::size_t limit,std::span<std::uint8_t> out) noexcept
{
    return valid_codec(codec)&&!audio.empty()&&prefix_size<=limit&&
        audio.size()<=limit-prefix_size&&out.size()>=prefix_size+audio.size();
}
}
// Normal voice uses Type::voice and Flag::unencrypted.
[[nodiscard]] inline std::optional<std::size_t> build_voice_payload(
    std::uint16_t id,VoiceCodec codec,std::span<const std::uint8_t> audio,
    std::span<std::uint8_t> out) noexcept
{
    if(!voice_detail::fits(codec,audio,3,voice_payload_limit,out))return std::nullopt;
    voice_detail::prefix(out,id,codec);
    std::copy(audio.begin(),audio.end(),out.begin()+3);
    return 3+audio.size();
}
// Targeted whisper uses Type::voice_whisper and Flag::unencrypted.
// Reject count truncation, no targets, empty audio and oversize datagrams.
[[nodiscard]] inline std::optional<std::size_t> build_whisper_payload(
    std::uint16_t id,VoiceCodec codec,std::span<const std::uint64_t> channels,
    std::span<const std::uint16_t> clients,std::span<const std::uint8_t> audio,
    std::span<std::uint8_t> out) noexcept
{
    const auto offset=whisper_audio_offset(channels.size(),clients.size());
    if(!offset||!voice_detail::fits(codec,audio,*offset,whisper_payload_limit,out))return std::nullopt;
    voice_detail::prefix(out,id,codec);
    out[3]=static_cast<std::uint8_t>(channels.size());
    out[4]=static_cast<std::uint8_t>(clients.size());
    std::size_t cursor=5;
    for(const auto channel:channels){voice_detail::write64(out.data()+cursor,channel);cursor+=8;}
    for(const auto client:clients){write_be16(out.data()+cursor,client);cursor+=2;}
    std::copy(audio.begin(),audio.end(),out.begin()+cursor);
    return *offset+audio.size();
}
// Group whisper additionally requires Flag::new_protocol. The caller
// selects the correct group ID and target semantics and checks permissions.
[[nodiscard]] inline std::optional<std::size_t> build_group_whisper_payload(
    std::uint16_t id,VoiceCodec codec,WhisperGroupType type,WhisperGroupTarget target,
    std::uint64_t target_id,std::span<const std::uint8_t> audio,
    std::span<std::uint8_t> out) noexcept
{
    if(static_cast<unsigned>(type)>3||static_cast<unsigned>(target)>6||
        !voice_detail::fits(codec,audio,13,whisper_payload_limit,out))return std::nullopt;
    voice_detail::prefix(out,id,codec);
    out[3]=static_cast<std::uint8_t>(type);out[4]=static_cast<std::uint8_t>(target);
    voice_detail::write64(out.data()+5,target_id);
    std::copy(audio.begin(),audio.end(),out.begin()+13);
    return 13+audio.size();
}

inline constexpr std::size_t inbound_voice_payload_limit =
    receive_buffer_limit - mac_size - header_size(Direction::server_to_client);
struct IncomingVoiceView {
    std::uint16_t voice_id;
    std::uint16_t sender_id;
    VoiceCodec codec;
    bool whisper;
    std::span<const std::uint8_t> audio;
};
enum class VoicePacketProtection { authenticated, cleartext };
// Optional synchronous observer for normal inbound voice. The caller owns
// channel/sender admission, cleartext sequencing and the decoder. Neither
// the payload nor its span may be retained and the callback cannot reenter.
struct IncomingVoiceSink {
    void* context=nullptr;
    bool (*consume)(void*,const IncomingVoiceView&,VoicePacketProtection) noexcept=nullptr;
    bool allow_cleartext=false;
    // Strict authenticated mode, independent of the legacy parsed callback.
    // Outer sequence comes from the successful EAX open, not inner voice_id.
    // Delivery is fire-and-forget: a policy drop still consumes replay state.
    void (*authenticated)(void*,Sequence,const IncomingVoiceView&,std::span<const std::uint8_t>) noexcept=nullptr;
    [[nodiscard]] bool enabled()const noexcept{return consume||authenticated;}
};
// S2C layout from AudioPacketReader.Write: ID, sender, codec, data.
// Borrowed view, no authentication, sequence admission, jitter handling
// or decoding. The caller must enforce endpoint/session/cleartext policy.
// Like the actual managed reader, ignore frames without audio; a single
// audio byte is still delivered. Reject unsupported wire codecs.
[[nodiscard]] inline std::optional<IncomingVoiceView> parse_incoming_voice(
    Type type, std::span<const std::uint8_t> payload) noexcept
{
    if ((type != Type::voice && type != Type::voice_whisper) ||
        payload.size() < 6 || payload.size() > inbound_voice_payload_limit)
        return std::nullopt;
    const auto codec = static_cast<VoiceCodec>(payload[4]);
    if (!voice_detail::valid_codec(codec)) return std::nullopt;
    return IncomingVoiceView{read_be16(payload.data()),
        read_be16(payload.data()+2), codec, type == Type::voice_whisper,
        payload.subspan(5)};
}
} // namespace mssv::ts
#endif
