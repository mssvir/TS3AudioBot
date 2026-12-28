#include "mssv/opus_stream.h"
#include "mssv/ts_voice_decoder_pool.h"
#include "mssv/ts_voice_mix_session.h"
#include <opus.h>

#include <algorithm>
#include <array>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <vector>

namespace {
using Stream = std::unique_ptr<mssv_opus_stream, decltype(&mssv_opus_destroy)>;
using Encoder = std::unique_ptr<OpusEncoder, decltype(&opus_encoder_destroy)>;
using Decoder = std::unique_ptr<OpusDecoder, decltype(&opus_decoder_destroy)>;

void expect(bool condition, const char* message)
{
    if (!condition) { throw std::runtime_error(message); }
}

Stream create(uint32_t channels, int32_t bitrate)
{
    mssv_opus_stream* raw = nullptr;
    expect(mssv_opus_create(channels, bitrate, &raw) == 0 && raw, "create");
    return Stream(raw, mssv_opus_destroy);
}

void compare(uint32_t channels, int32_t bitrate)
{
    auto stream = create(channels, bitrate);
    int error = OPUS_OK;
    Encoder direct(opus_encoder_create(48000, static_cast<int>(channels),
        channels == 1 ? OPUS_APPLICATION_VOIP : OPUS_APPLICATION_AUDIO, &error), opus_encoder_destroy);
    expect(direct && error == OPUS_OK, "reference encoder");
    expect(opus_encoder_ctl(direct.get(), OPUS_SET_BITRATE(bitrate)) == OPUS_OK, "reference bitrate");
    Decoder decoder(opus_decoder_create(48000, static_cast<int>(channels), &error), opus_decoder_destroy);
    expect(decoder && error == OPUS_OK, "decoder");
    std::vector<opus_int16> samples(960u * channels);
    std::vector<uint8_t> pcm(samples.size() * 2);
    std::array<uint8_t, MSSV_OPUS_PACKET_CAPACITY + 2> actual{};
    std::array<uint8_t, MSSV_OPUS_PACKET_CAPACITY> expected{};
    std::vector<opus_int16> decoded(samples.size());
    for (unsigned frame = 0; frame < 20; ++frame) {
        for (std::size_t i = 0; i < samples.size(); ++i) {
            samples[i] = static_cast<opus_int16>(static_cast<int>((i * 113u + frame * 177u) % 60001u) - 30000);
            auto bits = static_cast<uint16_t>(samples[i]);
            pcm[2 * i] = static_cast<uint8_t>(bits & 255u);
            pcm[2 * i + 1] = static_cast<uint8_t>(bits >> 8);
        }
        if (frame == 10) {
            expect(mssv_opus_set_bitrate(stream.get(), 64000) == 0, "change bitrate");
            expect(opus_encoder_ctl(direct.get(), OPUS_SET_BITRATE(64000)) == OPUS_OK, "reference change");
        }
        actual.fill(0x5a);
        uint32_t used = 42, packet = 42;
        expect(mssv_opus_push(stream.get(), pcm.data(), 3, &used, actual.data() + 1,
            MSSV_OPUS_PACKET_CAPACITY - 1, &packet) == MSSV_OPUS_BAD_ARGUMENT &&
            used == 0 && packet == 0, "reject short capacity without consumption");
        expect(mssv_opus_push(stream.get(), pcm.data(), 3, &used, actual.data() + 1,
            MSSV_OPUS_PACKET_CAPACITY, &packet) == MSSV_OPUS_NEED_MORE && used == 3 && packet == 0, "fragment");
        expect(mssv_opus_push(stream.get(), pcm.data() + 3, static_cast<uint32_t>(pcm.size() - 3),
            &used, actual.data() + 1, MSSV_OPUS_PACKET_CAPACITY, &packet) == MSSV_OPUS_PACKET &&
            used == pcm.size() - 3, "complete packet");
        const auto count = opus_encode(direct.get(), samples.data(), 960, expected.data(), expected.size());
        expect(count > 0 && packet == static_cast<uint32_t>(count), "exact reference length");
        expect(std::equal(expected.begin(), expected.begin() + count, actual.begin() + 1), "exact reference packet");
        expect(actual.front() == 0x5a && actual.back() == 0x5a, "output boundary canaries");
        expect(opus_decode(decoder.get(), actual.data() + 1, static_cast<int>(packet),
            decoded.data(), 960, 0) == 960, "decode 20 ms");
    }

    uint32_t used = 0, packet = 0;
    expect(mssv_opus_push(stream.get(), pcm.data(), 1, &used, actual.data(),
        MSSV_OPUS_PACKET_CAPACITY, &packet) == 0 && used == 1, "partial before reset");
    expect(mssv_opus_reset(stream.get()) == 0, "reset");
    auto fresh = create(channels, 64000);
    std::array<uint8_t, MSSV_OPUS_PACKET_CAPACITY> fresh_packet{};
    uint32_t fresh_size = 0;
    expect(mssv_opus_push(stream.get(), pcm.data(), static_cast<uint32_t>(pcm.size()), &used,
        actual.data(), MSSV_OPUS_PACKET_CAPACITY, &packet) == 1 && used == pcm.size(), "after reset");
    expect(mssv_opus_push(fresh.get(), pcm.data(), static_cast<uint32_t>(pcm.size()), &used,
        fresh_packet.data(), fresh_packet.size(), &fresh_size) == 1, "fresh reference");
    expect(packet == fresh_size && std::equal(fresh_packet.begin(), fresh_packet.begin() + fresh_size,
        actual.begin()), "reset drops partial and preserves bitrate");
}

void compare_decode(uint32_t channels)
{
    int error=OPUS_OK;
    Encoder encoder(opus_encoder_create(48000,static_cast<int>(channels),
        OPUS_APPLICATION_AUDIO,&error),opus_encoder_destroy);
    expect(encoder&&error==OPUS_OK,"decoder fixture encoder");
    Decoder direct(opus_decoder_create(48000,static_cast<int>(channels),&error),opus_decoder_destroy);
    expect(direct&&error==OPUS_OK,"reference decoder");
    mssv_opus_decoder* raw=nullptr;
    expect(mssv_opus_decoder_create(channels,&raw)==0&&raw,"native decoder create");
    std::unique_ptr<mssv_opus_decoder,decltype(&mssv_opus_decoder_destroy)> native(raw,mssv_opus_decoder_destroy);
    std::array<opus_int16,1920> input{},reference{};
    std::array<uint8_t,MSSV_OPUS_PACKET_CAPACITY> packet{};
    std::array<uint8_t,MSSV_OPUS_DECODE_PCM_CAPACITY+2> pcm{};
    for(unsigned frame=0;frame<6;++frame) {
        for(std::size_t i=0;i<960u*channels;++i)
            input[i]=static_cast<opus_int16>(static_cast<int>((i*71u+frame*111u)%20001u)-10000);
        const auto count=opus_encode(encoder.get(),input.data(),960,packet.data(),packet.size());
        expect(count>0,"decoder fixture packet");
        pcm.fill(0x5a);uint32_t bytes=99;
        expect(mssv_opus_decode(native.get(),packet.data(),static_cast<uint32_t>(count),
            pcm.data()+1,3839,&bytes)==MSSV_OPUS_BAD_ARGUMENT&&bytes==0&&
            std::all_of(pcm.begin(),pcm.end(),[](uint8_t b){return b==0x5a;}),"short output atomic");
        expect(mssv_opus_decode(native.get(),packet.data(),static_cast<uint32_t>(count),
            pcm.data()+1,3840,&bytes)==MSSV_OPUS_PACKET&&bytes==3840,"decode stereo bytes");
        expect(opus_decode(direct.get(),packet.data(),count,reference.data(),960,0)==960,"direct decode");
        for(std::size_t i=0;i<960;++i) {
            for(std::size_t ch=0;ch<2;++ch) {
                const auto bits=static_cast<uint16_t>(reference[i*channels+(channels==1?0:ch)]);
                const auto pos=1+i*4+ch*2;
                expect(pcm[pos]==static_cast<uint8_t>(bits)&&
                    pcm[pos+1]==static_cast<uint8_t>(bits>>8),"exact LE16 stereo parity");
            }
        }
        expect(pcm.front()==0x5a&&pcm[3841]==0x5a,"decode canaries");
        if(frame==2) {
            expect(mssv_opus_decoder_reset(native.get())==0,"native decoder reset");
            expect(opus_decoder_ctl(direct.get(),OPUS_RESET_STATE)==OPUS_OK,"reference decoder reset");
        }
    }
    uint32_t bytes=9;
    expect(mssv_opus_decode(native.get(),packet.data(),0,pcm.data(),pcm.size(),&bytes)==
        MSSV_OPUS_BAD_ARGUMENT&&bytes==0,"empty packet");
    expect(mssv_opus_decode(native.get(),packet.data(),MSSV_OPUS_DECODE_MAX_PACKET+1,
        pcm.data(),pcm.size(),&bytes)==MSSV_OPUS_BAD_ARGUMENT&&bytes==0,"oversize packet rejected before read");
}

void voice_decoder_pool()
{
    using namespace mssv::ts;
    using R=VoiceDecodeStatus;
    int error=OPUS_OK;
    Encoder encoder(opus_encoder_create(48000,1,OPUS_APPLICATION_VOIP,&error),opus_encoder_destroy);
    expect(encoder&&error==OPUS_OK,"pool fixture encoder");
    std::array<opus_int16,960> input{};
    std::array<uint8_t,MSSV_OPUS_PACKET_CAPACITY> packet{};
    const auto n=opus_encode(encoder.get(),input.data(),960,packet.data(),packet.size());
    expect(n>0,"pool fixture packet");
    const auto bytes=std::span<const uint8_t>(packet).first(static_cast<std::size_t>(n));
    IncomingVoiceView voice{0,1,VoiceCodec::opus_voice,false,bytes};
    VoiceDecoderPool<2> pool;
    std::array<uint8_t,MSSV_OPUS_DECODE_PCM_CAPACITY> pcm{},reference{};
    expect(pool.decode(1,voice,0,pcm).status==R::stale_epoch&&pool.begin(1)&&!pool.begin(2),"pool epoch");
    expect(pool.decode(1,voice,1,std::span{pcm}.first(1)).status==R::invalid&&pool.size()==0,"short output");
    const auto first=pool.decode(1,voice,1,pcm);
    expect(first.status==R::decoded&&first.pcm_size==3840&&pool.size()==1,"first sender");
    voice.sender_id=2;
    expect(pool.decode(1,voice,2,reference).status==R::decoded&&
        std::equal(pcm.begin(),pcm.begin()+3840,reference.begin())&&pool.size()==2,"independent decoder state");
    voice.sender_id=3;
    expect(pool.decode(1,voice,3,pcm).status==R::capacity&&pool.size()==2,"bounded sender admission");
    voice.sender_id=1;voice.codec=VoiceCodec::speex_narrowband;
    expect(pool.decode(1,voice,4,pcm).status==R::unsupported&&pool.size()==2,"unsupported codec");
    voice.codec=VoiceCodec::opus_music;
    expect(pool.decode(1,voice,5,pcm).status==R::decoded&&pool.size()==2,"replace codec for sender");
    expect(pool.expire(1,6,4)==1&&pool.size()==1,"expire only idle sender");
    expect(!pool.expire(1,5,4)&&!pool.remove(2,1)&&pool.remove(1,1)&&pool.size()==0,"monotonic and remove");
    expect(pool.close(1)&&!pool.begin(1)&&pool.begin(2)&&pool.size()==0&&
        pool.decode(1,voice,7,pcm).status==R::stale_epoch,"session isolation");
}

void voice_mix_session()
{
    using namespace mssv::ts;
    using R=VoiceMixInput;
    int error=OPUS_OK;
    Encoder encoder(opus_encoder_create(48000,1,OPUS_APPLICATION_VOIP,&error),opus_encoder_destroy);
    expect(encoder&&error==OPUS_OK,"mix fixture encoder");
    std::array<opus_int16,960> input{};
    for(std::size_t i=0;i<input.size();++i)
        input[i]=static_cast<opus_int16>(static_cast<int>(i%100)*100-5000);
    std::array<uint8_t,MSSV_OPUS_PACKET_CAPACITY> packet{};
    const auto n=opus_encode(encoder.get(),input.data(),960,packet.data(),packet.size());
    expect(n>0,"mix fixture packet");
    IncomingVoiceView voice{0,1,VoiceCodec::opus_voice,false,
        std::span<const uint8_t>(packet).first(static_cast<std::size_t>(n))};
    VoiceMixSession<2,2048> session;
    std::array<uint8_t,MSSV_OPUS_DECODE_PCM_CAPACITY> scratch{},out{};
    expect(session.push(1,voice,0,scratch)==R::stale_epoch&&session.begin(1)&&
        !session.begin(2),"mix epoch");
    expect(session.push(1,voice,1,scratch)==R::queued&&session.size()==1,"decode to mixer");
    const auto expected=scratch;
    expect(session.pull(1,std::span{out}.first(3840))==3840&&
        std::equal(expected.begin(),expected.begin()+3840,out.begin()),"single sender PCM parity");
    expect(session.push(1,voice,2,scratch)==R::queued&&session.push(1,voice,3,scratch)==R::queued&&
        session.push(1,voice,4,scratch)==R::overflow,"bounded ring, drop whole decoded frame");
    voice.sender_id=2;
    expect(session.push(1,voice,5,scratch)==R::queued&&session.size()==2,"second sender");
    voice.sender_id=3;
    expect(session.push(1,voice,6,scratch)==R::capacity&&session.size()==2,"shared capacity");
    expect(session.expire(1,7,4)==1&&session.size()==1,"overflow does not refresh idle");
    expect(!session.remove(2,2)&&session.remove(1,2)&&session.pull(1,out)==0,"prune queued PCM with decoder");
    expect(session.push(1,voice,8,scratch)==R::queued&&session.close(1)&&
        !session.pull(1,out)&&!session.begin(1)&&session.begin(2)&&session.pull(2,out)==0&&
        session.push(1,voice,9,scratch)==R::stale_epoch,"teardown and stale data isolation");
}
}

int main()
{
    try {
        expect(mssv_opus_abi_version() == MSSV_OPUS_ABI_VERSION, "ABI");
        expect(mssv_opus_codec_version_string() != nullptr &&
            mssv_opus_codec_version_string() == opus_get_version_string(), "same loaded codec version address");
        mssv_opus_stream* raw = nullptr;
        expect(mssv_opus_create(3, 32000, &raw) == MSSV_OPUS_BAD_ARGUMENT && !raw, "invalid channels");
        expect(mssv_opus_create(2, 0, &raw) == MSSV_OPUS_BAD_ARGUMENT && !raw, "invalid bitrate");
        voice_decoder_pool();
        voice_mix_session();
        compare_decode(1);
        compare_decode(2);
        mssv_opus_decoder* bad_decoder=nullptr;
        expect(mssv_opus_decoder_create(3,&bad_decoder)==MSSV_OPUS_BAD_ARGUMENT&&!bad_decoder,"invalid decoder channels");
        mssv_opus_decoder_destroy(nullptr);
        compare(1, 16384);
        compare(2, 32768);
        mssv_opus_destroy(nullptr);
        std::cout << "mssv Opus stream tests: ok\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
