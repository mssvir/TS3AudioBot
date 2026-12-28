// Licensed under the Open Software License v. 3.0.
#pragma once
#include <array>
#include <cstdint>
#include <limits>
#include <optional>
#include <string>
#include <string_view>
namespace mssv {
// Serialized native BotManager ownership table. A slot is not reusable until
// its asynchronous stop has completed. Generation-tagged callbacks cannot
// mutate a replacement. Transport/config creation remain caller-owned.
template<std::size_t Capacity> class BotRegistry final {
    static_assert(Capacity>0&&Capacity<=65536);
public:
    enum class Phase { empty, starting, running, stopping };
    struct Handle {std::size_t id;std::uint64_t generation;bool operator==(const Handle&)const=default;};
    struct Reservation {Handle handle;bool created;};
    [[nodiscard]] std::optional<Reservation> reserve(std::string_view name){
        if(shutting_down_||name.size()>256||name.find('\0')!=name.npos)return {};
        if(!name.empty())for(std::size_t i=0;i<Capacity;++i)
            if(slots_[i].phase!=Phase::empty&&slots_[i].name==name){
                if(slots_[i].phase==Phase::stopping)return {};
                return Reservation{{i,slots_[i].generation},false};
            }
        if(generation_==std::numeric_limits<std::uint64_t>::max())return {};
        for(std::size_t i=0;i<Capacity;++i)if(slots_[i].phase==Phase::empty){
            auto& s=slots_[i];s.name=name;s.generation=++generation_;s.phase=Phase::starting;
            return Reservation{{i,s.generation},true};
        }
        return {};
    }
    [[nodiscard]] bool ready(Handle h)noexcept {
        auto s=find(h);if(!s||s->phase!=Phase::starting||shutting_down_)return false;
        s->phase=Phase::running;return true;
    }
    [[nodiscard]] bool begin_stop(Handle h)noexcept {
        auto s=find(h);if(!s||s->phase==Phase::stopping)return false;
        s->phase=Phase::stopping;return true;
    }
    [[nodiscard]] bool finish_stop(Handle h)noexcept {
        auto s=find(h);if(!s||s->phase!=Phase::stopping)return false;
        s->name.clear();s->phase=Phase::empty;return true;
    }
    void shutdown()noexcept {
        shutting_down_=true;for(auto& s:slots_)if(s.phase!=Phase::empty)s.phase=Phase::stopping;
    }
    [[nodiscard]] std::optional<Handle> at(std::size_t i)const noexcept {
        if(i>=Capacity||slots_[i].phase==Phase::empty)return {};
        return Handle{i,slots_[i].generation};
    }
    [[nodiscard]] Phase phase(Handle h)const noexcept {
        if(h.id>=Capacity||slots_[h.id].generation!=h.generation)return Phase::empty;
        return slots_[h.id].phase;
    }
    [[nodiscard]] std::size_t running()const noexcept {
        std::size_t n=0;for(const auto& s:slots_)if(s.phase==Phase::running)++n;return n;
    }
private:
    struct Slot {std::string name;std::uint64_t generation=0;Phase phase=Phase::empty;};
    Slot* find(Handle h)noexcept {return phase(h)==Phase::empty?nullptr:&slots_[h.id];}
    std::array<Slot,Capacity> slots_{};
    std::uint64_t generation_=0;bool shutting_down_=false;
};
}
