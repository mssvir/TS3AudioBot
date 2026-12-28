// TSLib contributors. Licensed under OSL-3.0.
#pragma once
#include "mssv/ts_voice_payload.h"
#include "mssv/ts_protocol_catalog.h"
#include "mssv/pcm_processing.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <memory>
#include <optional>
#include <span>
#include <vector>

namespace mssv::audio {
// A serialized graph with synchronous borrowed spans. No callback may retain
// data/meta or reenter/mutate the graph. Connections are non-owning except
// the explicit Chain and stream owners below.
enum class TargetSendMode { none,voice,whisper,whisper_group };
enum class PipeControl { data,empty_tick };
struct MetaIn {std::uint16_t sender=0;bool whisper=false;};
struct MetaOut {
    TargetSendMode send_mode=TargetSendMode::none;
    std::uint64_t target_id=0;
    ts::WhisperGroupTarget group_target{};
    ts::WhisperGroupType group_type{};
    std::span<const std::uint64_t> channel_ids;
    std::span<const std::uint16_t> client_ids;
};
struct Meta {
    std::optional<ts::catalog::Codec> codec;
    MetaIn in;
    std::optional<MetaOut> out;
};
struct SampleInfo {int sample_rate,channels,bits_per_sample;};
struct Read {std::size_t bytes=0;std::optional<Meta> meta;bool success=true;};
class PassiveProducer {
public:
    virtual ~PassiveProducer()=default;
    virtual Read read(std::span<std::uint8_t>)=0;
};
class PassiveConsumer {
public:
    virtual ~PassiveConsumer()=default;
    virtual bool active()const noexcept=0;
    virtual bool write(std::span<std::uint8_t>,Meta*)=0;
};
class ActiveProducer {
    PassiveConsumer* out_=nullptr;
public:
    virtual ~ActiveProducer()=default;
    PassiveConsumer* out()const noexcept{return out_;}
    void set_out(PassiveConsumer* value)noexcept{out_=value;}
};
class ActiveConsumer {
    PassiveProducer* in_=nullptr;
public:
    virtual ~ActiveConsumer()=default;
    PassiveProducer* in()const noexcept{return in_;}
    void set_in(PassiveProducer* value)noexcept{in_=value;}
};
class Pipe:public PassiveConsumer,public ActiveProducer {
public:
    bool active()const noexcept override{return out()&&out()->active();}
protected:
    bool forward(std::span<std::uint8_t> data,Meta* meta){return !out()||out()->write(data,meta);}
};
inline bool mono_to_stereo(std::span<std::uint8_t> capacity,std::size_t& length)noexcept{
    if(length%2||length>capacity.size()/2||capacity.size()>MSSV_PCM_MAX_BYTES)return false;
    if(mssv_pcm_mono_to_stereo(capacity.data(),static_cast<std::uint32_t>(length),static_cast<std::uint32_t>(capacity.size()))!=0)return false;
    length*=2;return true;
}
class CheckActivePipe final:public Pipe {
public:
    bool write(std::span<std::uint8_t> data,Meta* meta)override{
        return data.empty()||!active()||forward(data,meta);
    }
};
class VolumePipe final:public Pipe {
public:
    using Adjust=bool(*)(std::span<std::uint8_t>,float);
    explicit VolumePipe(Adjust adjust=nullptr):adjust_(adjust){}
    float volume()const noexcept{return volume_;}
    bool set_volume(float value)noexcept{
        if(!std::isfinite(value))return false;
        value=std::abs(value);
        volume_=std::abs(value-1.f)<1e-4f?1.f:std::abs(value)<1e-4f?0.f:value;
        return true;
    }
    bool write(std::span<std::uint8_t> data,Meta* meta)override{
        if(!out())return true;
        if(adjust_){if(!adjust_(data,volume_))return false;}
        else if(data.size()>MSSV_PCM_MAX_BYTES||
            mssv_pcm_adjust_volume(data.data(),static_cast<std::uint32_t>(data.size()),volume_)!=0)return false;
        return forward(data,meta);
    }
private:
    Adjust adjust_;float volume_=0.f;
};
class StallCheckPipe final:public Pipe {
    bool stalled_=false;unsigned count_=0,good_=0;
public:
    void set_stall()noexcept{good_=0;stalled_=true;}
    bool write(std::span<std::uint8_t> data,Meta* meta)override{
        if(!out())return true;
        if(stalled_){
            if(++count_%10!=0)return true;
            if(++good_>5){count_=0;stalled_=false;}
        }
        return forward(data,meta);
    }
};
class StaticMetaPipe final:public Pipe {
    MetaOut target_;
    std::vector<std::uint64_t> channels_;
    std::vector<std::uint16_t> clients_;
    void clear_data()noexcept{channels_.clear();clients_.clear();target_.channel_ids={};target_.client_ids={};}
public:
    TargetSendMode send_mode()const noexcept{return target_.send_mode;}
    void set_none()noexcept{clear_data();target_.send_mode=TargetSendMode::none;}
    void set_voice()noexcept{clear_data();target_.send_mode=TargetSendMode::voice;}
    bool set_whisper(std::span<const std::uint64_t> channels,std::span<const std::uint16_t> clients){
        if(!ts::whisper_audio_offset(channels.size(),clients.size()))return false;
        std::vector<std::uint64_t> c(channels.begin(),channels.end());
        std::vector<std::uint16_t> u(clients.begin(),clients.end());
        clear_data();channels_.swap(c);clients_.swap(u);target_.send_mode=TargetSendMode::whisper;
        return true;
    }
    bool set_whisper_group(ts::WhisperGroupType type,ts::WhisperGroupTarget target,std::uint64_t id=0)noexcept{
        if(static_cast<unsigned>(type)>3||static_cast<unsigned>(target)>6)return false;
        clear_data();target_.send_mode=TargetSendMode::whisper_group;target_.group_type=type;target_.group_target=target;target_.target_id=id;return true;
    }
    bool write(std::span<std::uint8_t> data,Meta* meta)override{
        if(!out()||target_.send_mode==TargetSendMode::none)return true;
        Meta local;if(!meta)meta=&local;
        auto& m=meta->out.emplace();
        m=target_;
        if(m.send_mode==TargetSendMode::whisper){m.channel_ids=channels_;m.client_ids=clients_;}
        return forward(data,meta);
    }
};
class AudioPacketReader final:public Pipe {
public:
    bool write(std::span<std::uint8_t> data,Meta* meta)override{
        if(!out()||!meta||data.size()<6)return true;
        auto voice=ts::parse_incoming_voice(meta->in.whisper?ts::Type::voice_whisper:ts::Type::voice,data);
        if(!voice)return false;
        meta->in.sender=voice->sender_id;meta->codec=static_cast<ts::catalog::Codec>(voice->codec);
        return forward(data.subspan(5),meta);
    }
};
class PassiveSplitterPipe final:public PassiveConsumer {
    static constexpr std::size_t max_consumers=32;
    std::array<PassiveConsumer*,max_consumers> consumers_{};
    std::size_t count_=0;
    std::vector<std::uint8_t> scratch_;
public:
    bool active()const noexcept override{
        for(std::size_t i=0;i<count_;++i)if(consumers_[i]->active())return true;
        return false;
    }
    bool add(PassiveConsumer& value)noexcept{
        if(&value==this)return false;
        for(std::size_t i=0;i<count_;++i)if(consumers_[i]==&value)return true;
        if(count_==max_consumers)return false;
        consumers_[count_++]=&value;return true;
    }
    bool remove(PassiveConsumer& value)noexcept{
        for(std::size_t i=0;i<count_;++i)if(consumers_[i]==&value){
            for(std::size_t j=i+1;j<count_;++j)consumers_[j-1]=consumers_[j];
            consumers_[--count_]=nullptr;return true;
        }
        return false;
    }
    void clear()noexcept{consumers_={};count_=0;}
    bool write(std::span<std::uint8_t> data,Meta* meta)override{
        if(!count_)return true;
        if(count_==1)return consumers_[0]->write(data,meta);
        if(data.size()>MSSV_PCM_MAX_BYTES)return false;
        if(scratch_.size()<data.size())scratch_.resize(data.size());
        auto copy=std::span{scratch_}.first(data.size());
        bool ok=true;
        for(std::size_t i=0;i+1<count_;++i){
            std::copy(data.begin(),data.end(),copy.begin());
            if(!consumers_[i]->write(copy,meta))ok=false;
        }
        return consumers_[count_-1]->write(data,meta)&&ok;
    }
};
// Owns only the optional splitter. Caller must keep producer and sinks
// alive and explicitly disconnect before destroying sinks. No implicit
// cycles; caller checks whole-graph acyclicity.
class Chain {
    ActiveProducer& source_;
    PassiveConsumer* original_;
    std::unique_ptr<PassiveSplitterPipe> split_;
public:
    explicit Chain(ActiveProducer& source):source_(source),original_(source.out()){}
    ~Chain(){source_.set_out(original_);}
    Chain(const Chain&)=delete;Chain& operator=(const Chain&)=delete;
    bool add(PassiveConsumer& sink){
        auto old=source_.out();
        if(!old){source_.set_out(&sink);return true;}
        if(old==&sink)return true;
        if(split_)return split_->add(sink);
        auto next=std::make_unique<PassiveSplitterPipe>();
        if(!next->add(sink)||!next->add(*old))return false;
        split_=std::move(next);source_.set_out(split_.get());return true;
    }
};
template<class Reader> Reader& into(PassiveProducer& producer,Reader& reader)noexcept{
    reader.set_in(&producer);return reader;
}
}
