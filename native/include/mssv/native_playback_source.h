// Licensed under OSL-3.0.
#pragma once
#include "mssv/native_audio_pipes.h"
#include "mssv/native_call_models.h"
#include <atomic>
#include <functional>
#include <memory>
#include <optional>
#include <utility>
namespace mssv {
// Atomic immutable snapshots: only lifecycle changes allocate. An old
// pending snapshot cannot publish after retirement/replacement. A reader
// retains its source lifetime while processing; resource stop/cleanup
// remains a separate explicit owner operation.
template<class T> class PlaybackSourceSlot {
public:
    struct State {std::shared_ptr<const void> generation;std::shared_ptr<T> value;};
    using Snapshot=std::shared_ptr<const State>;
    struct Begin {Snapshot pending;std::shared_ptr<T> retired;};
private:
    static Snapshot fresh(){
        return std::make_shared<const State>(State{std::make_shared<const unsigned char>(0),{}});
    }
    std::atomic<Snapshot> state_{fresh()};
public:
    PlaybackSourceSlot()=default;
    PlaybackSourceSlot(const PlaybackSourceSlot&)=delete;
    PlaybackSourceSlot& operator=(const PlaybackSourceSlot&)=delete;
    Snapshot current()const noexcept{return state_.load(std::memory_order_acquire);}
    bool is_current(const Snapshot& expected)const noexcept{return current()==expected;}
    std::optional<Begin> begin(const Snapshot& expected={}){
        auto next=fresh(),previous=current();
        for(;;){
            if(expected&&expected!=previous)return {};
            if(state_.compare_exchange_weak(previous,next,std::memory_order_acq_rel,std::memory_order_acquire))
                return Begin{next,previous->value};
        }
    }
    bool publish(const Snapshot& pending,std::shared_ptr<T> value){
        if(!pending||pending->value||!value)return false;
        auto next=std::make_shared<const State>(State{pending->generation,std::move(value)});
        auto expected=pending;
        return state_.compare_exchange_strong(expected,next,std::memory_order_acq_rel,std::memory_order_acquire);
    }
    bool retire(const Snapshot& active){
        if(!active||!active->value)return false;
        auto next=std::make_shared<const State>(State{active->generation,{}});
        auto expected=active;
        return state_.compare_exchange_strong(expected,next,std::memory_order_acq_rel,std::memory_order_acquire);
    }
};
namespace audio {
class PlayerSource:public PassiveProducer {
public:
    using EndHandler=std::function<void()>;
    using UpdateHandler=std::function<void(const NativeSongInfoChanged&)>;
    virtual std::optional<ResourceTicks> length()const noexcept=0;
    virtual std::optional<ResourceTicks> position()const noexcept=0;
    virtual bool seek(ResourceTicks)=0;
    virtual void set_end_handler(EndHandler)=0;
    virtual void set_update_handler(UpdateHandler)=0;
};
// Generic stream adapter, not the live ffmpeg source. Owns the wrapped
// producer and emits end once on successful EOF, not on I/O errors or
// zero-length read requests. No synthetic seek/length for live streams.
class StreamAudioPlayerSource final:public PlayerSource {
    std::unique_ptr<PassiveProducer> source_;
    EndHandler ended_;
    bool fired_=false;
public:
    explicit StreamAudioPlayerSource(std::unique_ptr<PassiveProducer> source={}):source_(std::move(source)){}
    void set_source(std::unique_ptr<PassiveProducer> source){source_=std::move(source);fired_=false;}
    std::optional<ResourceTicks> length()const noexcept override{return {};}
    std::optional<ResourceTicks> position()const noexcept override{return {};}
    bool seek(ResourceTicks)override{return false;}
    void set_end_handler(EndHandler handler)override{ended_=std::move(handler);}
    void set_update_handler(UpdateHandler)override{} // legacy stream emits no metadata updates
    void reset()noexcept{fired_=false;}
    Read read(std::span<std::uint8_t> out)override{
        if(!source_||out.empty())return {};
        auto r=source_->read(out);
        if(!r.success||r.bytes>out.size())return {0,{},false};
        if(!r.bytes&&!fired_){fired_=true;if(ended_)ended_();}
        return r;
    }
};
}
}
