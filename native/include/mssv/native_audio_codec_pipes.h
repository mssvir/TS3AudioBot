// TSLib contributors. Licensed under OSL-3.0.
#pragma once
#include "mssv/native_audio_pipes.h"
#include "mssv/opus_stream.h"
#include "mssv/ts_voice_decoder_pool.h"
#include "mssv/pcm_managed_mixdown.h"
#include <chrono>
#include <istream>
#include <limits>
#include <utility>
namespace mssv::audio {
// Linked native codec, 48 kHz LE16, 20 ms frames. Single serialized owner.
// A downstream failure is terminal until an explicit reset; bytes already
// consumed by the codec must never be resubmitted.
class EncoderPipe final:public Pipe {
    using Codec=ts::catalog::Codec;
    using Handle=std::unique_ptr<mssv_opus_stream,decltype(&mssv_opus_destroy)>;
    Handle stream_{nullptr,&mssv_opus_destroy};
    Codec codec_;
    std::int32_t bitrate_=0;
    bool failed_=false;
    std::array<std::uint8_t,MSSV_OPUS_PACKET_CAPACITY> packet_{};
public:
    explicit EncoderPipe(Codec codec,std::int32_t bitrate=0)noexcept:codec_(codec){
        if(codec!=Codec::OpusVoice&&codec!=Codec::OpusMusic)return;
        bitrate_=bitrate?bitrate:codec==Codec::OpusVoice?16384:32768;
        mssv_opus_stream* raw=nullptr;
        auto r=mssv_opus_create(codec==Codec::OpusVoice?1u:2u,bitrate_,&raw);
        stream_.reset(raw);failed_=r!=MSSV_OPUS_NEED_MORE;
    }
    bool valid()const noexcept{return stream_&&!failed_;}
    Codec codec()const noexcept{return codec_;}
    SampleInfo sample_info()const noexcept{return {48000,codec_==Codec::OpusVoice?1:2,16};}
    std::size_t packet_size()const noexcept{return 960u*2u*static_cast<unsigned>(sample_info().channels);}
    std::chrono::duration<double> play_length(std::size_t bytes)const noexcept{
        return std::chrono::duration<double>(static_cast<double>(bytes)/(48000.*2.*sample_info().channels));
    }
    std::int32_t bitrate()const noexcept{return bitrate_;}
    bool set_bitrate(std::int32_t value)noexcept{
        if(!valid()||value<1000||value>255000)return false;
        if(mssv_opus_set_bitrate(stream_.get(),value)!=MSSV_OPUS_NEED_MORE){failed_=true;return false;}
        bitrate_=value;return true;
    }
    bool reset()noexcept{
        if(!stream_)return false;
        failed_=mssv_opus_reset(stream_.get())!=MSSV_OPUS_NEED_MORE;return !failed_;
    }
    bool write(std::span<std::uint8_t> data,Meta* meta)override{
        if(!out())return true;
        if(!valid())return false;
        Meta local;if(!meta)meta=&local;
        while(!data.empty()){
            auto input=data.first(std::min<std::size_t>(data.size(),MSSV_OPUS_MAX_INPUT));
            std::uint32_t used=0,size=0;
            auto status=mssv_opus_push(stream_.get(),input.data(),static_cast<std::uint32_t>(input.size()),
                &used,packet_.data(),static_cast<std::uint32_t>(packet_.size()),&size);
            if(!used||used>input.size()||
                !((status==MSSV_OPUS_NEED_MORE&&!size)||(status==MSSV_OPUS_PACKET&&size&&size<=packet_.size()))){
                failed_=true;return false;
            }
            data=data.subspan(used);
            if(size){
                meta->codec=codec_;
                try{if(!forward(std::span{packet_}.first(size),meta)){failed_=true;return false;}}
                catch(...){failed_=true;throw;}
            }
        }
        return true;
    }
};
// Reuse the production-oriented bounded per-sender decoder pool. Caller
// owns transport admission, epoch lifecycle, packet ordering and idle
// cleanup. Empty input is forwarded without creating codec state.
template<std::size_t Capacity=16>
class DecoderPipe final:public Pipe {
    ts::VoiceDecoderPool<Capacity> pool_;
    std::array<std::uint8_t,MSSV_OPUS_DECODE_PCM_CAPACITY> pcm_{};
    std::uint64_t epoch_=0;
    bool active_epoch_=false;
    using Clock=std::chrono::steady_clock;
    static std::uint64_t time_ms()noexcept{
        auto n=std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now().time_since_epoch()).count();
        return n<0?0:static_cast<std::uint64_t>(n);
    }
public:
    SampleInfo sample_info()const noexcept{return {48000,2,16};}
    bool begin(std::uint64_t epoch)noexcept{
        if(!pool_.begin(epoch))return false;
        epoch_=epoch;active_epoch_=true;return true;
    }
    bool close(std::uint64_t epoch)noexcept{
        if(!pool_.close(epoch))return false;
        active_epoch_=false;return true;
    }
    bool remove(std::uint64_t epoch,std::uint16_t client)noexcept{return pool_.remove(epoch,client);}
    std::optional<std::size_t> expire(std::uint64_t epoch,std::uint64_t idle_ms)noexcept{
        return pool_.expire(epoch,time_ms(),idle_ms);
    }
    bool write(std::span<std::uint8_t> data,Meta* meta)override{
        if(!out()||!meta||!meta->codec)return true;
        const auto codec=*meta->codec;
        if(codec!=ts::catalog::Codec::OpusVoice&&codec!=ts::catalog::Codec::OpusMusic)return true;
        if(!active_epoch_||!meta->in.sender)return false;
        if(data.empty())return forward(data,meta);
        ts::IncomingVoiceView voice{0,meta->in.sender,static_cast<ts::VoiceCodec>(codec),meta->in.whisper,data};
        auto r=pool_.decode(epoch_,voice,time_ms(),pcm_);
        if(r.status!=ts::VoiceDecodeStatus::decoded||!r.pcm_size||r.pcm_size>pcm_.size()||r.pcm_size%4)return false;
        return forward(std::span{pcm_}.first(r.pcm_size),meta);
    }
};
// Generic owned stream source for blocking streams only. The nonblocking
// playback reactor continues to use its descriptor pump.
class StreamAudioProducer final:public PassiveProducer {
    std::unique_ptr<std::istream> stream_;
public:
    explicit StreamAudioProducer(std::unique_ptr<std::istream> stream):stream_(std::move(stream)){}
    Read read(std::span<std::uint8_t> out)override{
        if(!stream_)return {0,{},false};
        if(out.empty()||stream_->eof())return {};
        if(out.size()>static_cast<std::size_t>(std::numeric_limits<std::streamsize>::max()))return {0,{},false};
        stream_->read(reinterpret_cast<char*>(out.data()),static_cast<std::streamsize>(out.size()));
        auto count=stream_->gcount();
        if(count<0||static_cast<std::size_t>(count)>out.size()||stream_->bad()||(stream_->fail()&&!stream_->eof()))return {0,{},false};
        return {static_cast<std::size_t>(count),{},true};
    }
};
// Owned producer collection. Reads and membership changes are serialized.
// Remove transfers ownership; clear destroys registered sources. Single
// producer bypass preserves its metadata. Multi-source reads are limited
// to the legacy 4096-byte budget and clip only after accumulation.
class PassiveMergePipe final:public PassiveProducer {
    static constexpr std::size_t max_sources=32,multi_read_bytes=4096;
    std::vector<std::unique_ptr<PassiveProducer>> sources_;
    std::array<std::int32_t,multi_read_bytes/2> sum_{};
    std::array<std::uint8_t,multi_read_bytes> scratch_{};
public:
    std::size_t size()const noexcept{return sources_.size();}
    bool contains(const PassiveProducer& p)const noexcept{
        return std::any_of(sources_.begin(),sources_.end(),[&](const auto& x){return x.get()==&p;});
    }
    bool add(std::unique_ptr<PassiveProducer>& p){
        if(!p||p.get()==this||contains(*p)||size()>=max_sources)return false;
        sources_.push_back(std::move(p));return true;
    }
    std::unique_ptr<PassiveProducer> remove(const PassiveProducer& p)noexcept{
        auto i=std::find_if(sources_.begin(),sources_.end(),[&](const auto& x){return x.get()==&p;});
        if(i==sources_.end())return {};
        auto result=std::move(*i);sources_.erase(i);return result;
    }
    void clear()noexcept{sources_.clear();}
    Read read(std::span<std::uint8_t> out)override{
        if(sources_.empty()||out.empty())return {};
        if(sources_.size()==1){
            auto r=sources_[0]->read(out);
            if(r.bytes>out.size())return {0,{},false};
            return r;
        }
        const auto limit=std::min(out.size(),multi_read_bytes)&~std::size_t{1};
        if(!limit)return {};
        std::fill_n(sum_.begin(),limit/2,0);
        std::size_t bytes=0;std::optional<Meta> meta;
        for(auto& source:sources_){
            auto r=source->read(std::span{scratch_}.first(limit));
            if(!r.success||r.bytes>limit||r.bytes%2)return {0,{},false};
            meta=std::move(r.meta);
            bytes=std::max(bytes,r.bytes);
            if(r.bytes&&mssv_pcm_mix_accumulate(scratch_.data(),sum_.data(),static_cast<std::uint32_t>(r.bytes/2))!=0)
                return {0,{},false};
        }
        if(bytes&&mssv_pcm_mix_finish(sum_.data(),out.data(),static_cast<std::uint32_t>(bytes/2))!=0)return {0,{},false};
        return {bytes,std::move(meta),true};
    }
};
// ClientMixdown uses the existing bounded stereo ring mixer instead of
// per-read linear buffer moves. Explicit partial acceptance is available
// to the owner; graph write reports incomplete acceptance as a failure.
template<std::size_t Senders=8>
class ClientMixdown final:public PassiveProducer,public PassiveConsumer {
    PcmManagedMixdown<Senders> mixer_;
public:
    bool active()const noexcept override{return true;}
    auto push(std::uint16_t sender,std::span<const std::uint8_t> pcm)noexcept{return mixer_.write(sender,pcm);}
    bool write(std::span<std::uint8_t> pcm,Meta* meta)override{
        if(pcm.empty()||!meta)return true;
        return push(meta->in.sender,pcm).accepted_bytes==pcm.size();
    }
    Read read(std::span<std::uint8_t> out)override{
        auto bytes=mixer_.read(out,0,out.size()&~std::size_t{3});
        return bytes?Read{*bytes,{},true}:Read{0,{},false};
    }
    bool remove(std::uint16_t sender)noexcept{return mixer_.remove(sender);}
    void clear()noexcept{mixer_.reset();}
};
}
