// Licensed under the Open Software License v. 3.0.
#ifndef MSSV_NATIVE_BOT_REGISTRY_H
#define MSSV_NATIVE_BOT_REGISTRY_H
#include "mssv/ts_connection_poll_set.h"

namespace mssv::ts {
// The managed API exposes these numeric values. A registered bot is
// Connecting until its lifecycle confirms; Offline templates are separate
// from active registrations. Unknown status during a work lease is not Offline.
enum class PanelBotStatus : unsigned { offline=0,connecting=1,connected=2 };
struct BotRegistration {
    std::size_t id=0;
    std::uint64_t generation=0;
    bool operator==(const BotRegistration&) const = default;
};
struct ActiveBotView {
    BotRegistration registration{};
    ConnectionPollHandle transport{};
    std::optional<std::string_view> name,server;
    std::optional<PanelBotStatus> status;
};
// Serialized, bounded active-bot directory on a shared poll set. Owns only
// metadata and registration handles; the caller owns the connection, guarded
// playback owner and media, and must keep them alive until release succeeds.
// No credentials, storage, HTTP/authentication, implicit retry or threads.
// Public numeric IDs may be reused, but all deferred operations must retain
// the full registration (generation). Returned text views borrow the registry
// and must be copied before release or any cross-thread/API use.
template<class PollSet,std::size_t Capacity=32>
class NativeBotRegistry final {
    static_assert(Capacity>0&&Capacity<=1024);
public:
    using Time=typename PollSet::Time;
    using Bot=typename PollSet::Bot;
    static constexpr std::size_t name_limit=128,server_limit=256;
    explicit NativeBotRegistry(PollSet& set) noexcept :set_(set){}
    NativeBotRegistry(const NativeBotRegistry&)=delete;
    NativeBotRegistry& operator=(const NativeBotRegistry&)=delete;
    [[nodiscard]] std::size_t size() const noexcept {return count_;}
    [[nodiscard]] bool closing() const noexcept {return closing_;}
    void close_admission() noexcept {closing_=true;}
    // Register a stopped, clean transport. Names are exact, case-sensitive
    // profile identifiers; empty means unnamed. Server is a redacted display
    // address only, not a launch endpoint, URL, password or authority decision.
    [[nodiscard]] std::optional<BotRegistration> attach(Bot& bot,
        std::string_view name,std::string_view server,Time now) noexcept
    {
        if(closing_||!valid_text(name,name_limit)||!valid_text(server,server_limit)||
            (!name.empty()&&by_name(name)))return std::nullopt;
        std::size_t id=0;
        for(;id<Capacity;++id)
            if(!slots_[id].handle&&slots_[id].generation!=
                std::numeric_limits<std::uint64_t>::max())break;
        if(id==Capacity)return std::nullopt;
        const auto handle=set_.attach(bot);
        if(!handle)return std::nullopt;
        const auto plan=set_.snapshot(*handle,now);
        if(!plan||plan->phase!=ReconnectPhase::stopped||plan->transport||plan->recover){
            (void)set_.detach(*handle);return std::nullopt;
        }
        auto& slot=slots_[id];
        ++slot.generation;slot.handle=*handle;
        std::copy(name.begin(),name.end(),slot.name.begin());
        std::copy(server.begin(),server.end(),slot.server.begin());
        slot.name_size=name.size();slot.server_size=server.size();++count_;
        return BotRegistration{id,slot.generation};
    }
    [[nodiscard]] std::optional<BotRegistration> by_id(std::size_t id) const noexcept
    {
        if(id>=Capacity||!slots_[id].handle)return std::nullopt;
        return BotRegistration{id,slots_[id].generation};
    }
    [[nodiscard]] std::optional<BotRegistration> by_name(std::string_view name) const noexcept
    {
        if(name.empty())return std::nullopt;
        for(std::size_t id=0;id<Capacity;++id){
            const auto& slot=slots_[id];
            if(slot.handle&&name==std::string_view(slot.name.data(),slot.name_size))
                return BotRegistration{id,slot.generation};
        }
        return std::nullopt;
    }
    [[nodiscard]] std::optional<ConnectionPollHandle> transport(BotRegistration bot) const noexcept
    {const auto* slot=find(bot);return slot?slot->handle:std::nullopt;}
    [[nodiscard]] bool start(BotRegistration bot,Time now,const ReconnectLaunch& launch) noexcept
    {
        const auto handle=transport(bot);
        return !closing_&&handle&&set_.start(*handle,now,launch);
    }
    [[nodiscard]] std::optional<ActiveBotView> view(BotRegistration bot,Time now) const noexcept
    {
        const auto* slot=find(bot);
        if(!slot)return std::nullopt;
        ActiveBotView out{bot,*slot->handle,{},{},{}};
        if(slot->name_size)out.name=std::string_view(slot->name.data(),slot->name_size);
        if(slot->server_size)out.server=std::string_view(slot->server.data(),slot->server_size);
        // snapshot returns nothing while a worker owns the connection.
        const auto plan=set_.snapshot(*slot->handle,now);
        if(plan)out.status=plan->phase==ReconnectPhase::connected&&
            !plan->report_failure&&!plan->recover&&plan->transport?
            PanelBotStatus::connected:PanelBotStatus::connecting;
        return out;
    }
    struct Snapshot {std::array<ActiveBotView,Capacity> items{};std::size_t count=0;};
    [[nodiscard]] Snapshot list(Time now) const noexcept
    {
        Snapshot out{};
        for(std::size_t id=0;id<Capacity;++id)
            if(const auto bot=by_id(id))
                if(const auto item=view(*bot,now))out.items[out.count++]=*item;
        return out;
    }
    // A caller's explicit cleanup result must cover media and bindings;
    // transport is independently checked here. A leased, reconnecting,
    // connected, abandoned or incomplete bot retains its registration.
    [[nodiscard]] bool release(BotRegistration bot,Time now,bool media_cleanup_verified) noexcept
    {
        auto* slot=find(bot);
        if(!slot||!media_cleanup_verified)return false;
        const auto plan=set_.snapshot(*slot->handle,now);
        if(!plan||plan->phase!=ReconnectPhase::stopped||plan->transport||plan->recover||
            !set_.detach(*slot->handle))return false;
        const auto generation=slot->generation;
        *slot=Slot{};slot->generation=generation;--count_;return true;
    }
private:
    struct Slot {
        std::optional<ConnectionPollHandle> handle;
        std::uint64_t generation=0;
        std::array<char,name_limit> name{};
        std::array<char,server_limit> server{};
        std::size_t name_size=0,server_size=0;
    };
    static bool valid_text(std::string_view s,std::size_t limit) noexcept
    {
        if(s.size()>limit||!valid_command_utf8(s))return false;
        for(const unsigned char c:s)if(c<0x20||c==0x7f)return false;
        return true;
    }
    const Slot* find(BotRegistration bot) const noexcept
    {
        return bot.id<Capacity&&bot.generation&&slots_[bot.id].handle&&
            slots_[bot.id].generation==bot.generation?&slots_[bot.id]:nullptr;
    }
    Slot* find(BotRegistration bot) noexcept
    {
        return bot.id<Capacity&&bot.generation&&slots_[bot.id].handle&&
            slots_[bot.id].generation==bot.generation?&slots_[bot.id]:nullptr;
    }
    PollSet& set_;
    std::array<Slot,Capacity> slots_{};
    std::size_t count_=0;
    bool closing_=false;
};
} // namespace mssv::ts
#endif
