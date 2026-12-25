// Licensed under the Open Software License v. 3.0.
#ifndef MSSV_NATIVE_BOT_CATALOG_H
#define MSSV_NATIVE_BOT_CATALOG_H
#include "mssv/native_bot_registry.h"

namespace mssv::ts {
// Read-only projection of existing managed BotInfo. This is not a public
// HTTP endpoint. Authorization, request parsing, serialization, storage
// and actual panel parity are separate gates. Never use a projected Id
// to mutate a bot: resolve a generation-bearing registration separately.
struct OfflineBotTemplateView {
    std::string_view name;
    std::optional<std::string_view> server;
};
struct PanelBotInfoView {
    std::optional<std::size_t> id;
    std::optional<std::string_view> name,server;
    PanelBotStatus status=PanelBotStatus::offline;
};
enum class BotCatalogStatus { ready,invalid,capacity,unavailable };
template<std::size_t Capacity>
struct BotCatalog {
    static_assert(Capacity>0&&Capacity<=2048);
    BotCatalogStatus status=BotCatalogStatus::invalid;
    std::array<PanelBotInfoView,Capacity> items{};
    std::size_t count=0;
    [[nodiscard]] std::optional<PanelBotInfoView> by_id(std::size_t id) const noexcept
    {
        if(status!=BotCatalogStatus::ready)return std::nullopt;
        for(std::size_t i=0;i<count;++i)
            if(items[i].id==id)return items[i];
        return std::nullopt;
    }
    [[nodiscard]] std::optional<PanelBotInfoView> by_template(std::string_view name) const noexcept
    {
        if(status!=BotCatalogStatus::ready||name.empty())return std::nullopt;
        for(std::size_t i=0;i<count;++i)
            if(items[i].name==name)return items[i];
        return std::nullopt;
    }
};
namespace bot_catalog_detail {
inline bool valid_text(std::string_view value,std::size_t max) noexcept
{
    if(value.size()>max||!valid_command_utf8(value))return false;
    for(const unsigned char c:value)if(c<0x20||c==0x7f)return false;
    return true;
}
inline bool valid_server(std::optional<std::string_view> value) noexcept
{return !value||valid_text(*value,256);}
}
// Managed bot/list projects named active bots first, then configured
// templates without a named active match, then unnamed active bots.
// Preserve the caller's order within each group. Duplicate input names
// or IDs are configuration/ownership errors, not an arbitrary winner.
// No partial result on failure, including when a worker lease temporarily
// hides an active status. Views borrow inputs until owner serialization;
// do not retain across a mutation or pass them to another thread.
template<std::size_t Capacity=160>
[[nodiscard]] BotCatalog<Capacity> project_bot_catalog(
    std::span<const ActiveBotView> active,
    std::span<const OfflineBotTemplateView> templates) noexcept
{
    using S=BotCatalogStatus;
    using Result=BotCatalog<Capacity>;
    if(active.size()>Capacity||templates.size()>Capacity)
        return Result{S::capacity};
    const auto named=[](const ActiveBotView& item){
        return item.name&&!item.name->empty();
    };
    for(std::size_t i=0;i<active.size();++i){
        const auto& item=active[i];
        if(!item.registration.generation||
            item.registration.id>static_cast<std::size_t>(std::numeric_limits<std::int32_t>::max())||
            (item.name&&!bot_catalog_detail::valid_text(*item.name,128))||
            !bot_catalog_detail::valid_server(item.server))return Result{S::invalid};
        if(!item.status)return Result{S::unavailable};
        if(*item.status!=PanelBotStatus::connecting&&*item.status!=PanelBotStatus::connected)
            return Result{S::invalid};
        for(std::size_t j=0;j<i;++j)
            if(active[j].registration.id==item.registration.id||
                (named(item)&&named(active[j])&&active[j].name==item.name))
                return Result{S::invalid};
    }
    for(std::size_t i=0;i<templates.size();++i){
        const auto& item=templates[i];
        if(item.name.empty()||!bot_catalog_detail::valid_text(item.name,128)||
            !bot_catalog_detail::valid_server(item.server))return Result{S::invalid};
        for(std::size_t j=0;j<i;++j)
            if(templates[j].name==item.name)return Result{S::invalid};
    }
    Result out{S::ready};
    const auto append=[&](PanelBotInfoView info){
        if(out.count==Capacity)return false;
        out.items[out.count++]=info;return true;
    };
    for(const auto& item:active)
        if(named(item)&&!append({item.registration.id,item.name,item.server,*item.status}))
            return Result{S::capacity};
    for(const auto& item:templates){
        bool running=false;
        for(const auto& bot:active)
            if(named(bot)&&*bot.name==item.name){running=true;break;}
        if(!running&&!append({{},item.name,item.server,PanelBotStatus::offline}))
            return Result{S::capacity};
    }
    for(const auto& item:active)
        if(!named(item)&&!append({item.registration.id,item.name,item.server,*item.status}))
            return Result{S::capacity};
    return out;
}
} // namespace mssv::ts
#endif
