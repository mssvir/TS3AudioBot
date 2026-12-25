// Licensed under the Open Software License v. 3.0.
#ifndef MSSV_NATIVE_BOT_JSON_H
#define MSSV_NATIVE_BOT_JSON_H
#include "mssv/native_bot_catalog.h"
#include <charconv>

namespace mssv::ts {
enum class BotJsonStatus { ready,invalid,capacity,unavailable };
struct BotJsonResult {
    BotJsonStatus status=BotJsonStatus::invalid;
    std::size_t size=0; // bytes written, only on success
    std::size_t required=0; // exact bytes needed on ready/capacity
};
namespace bot_json_detail {
// Bound the maximum input to BotCatalog's documented capacity. Caller
// owns disjoint output storage. First pass counts and validates, so no
// output bytes are modified on invalid input or insufficient capacity.
class Writer final {
public:
    explicit Writer(char* data=nullptr) noexcept :data_(data){}
    void append(std::string_view s) noexcept
    {
        if(data_)std::copy(s.begin(),s.end(),data_+size_);
        size_+=s.size();
    }
    void quoted(std::optional<std::string_view> value) noexcept
    {
        if(!value){append("null");return;}
        append("\"");
        for(std::size_t i=0;i<value->size();++i){
            const auto c=(*value)[i];
            // Valid UTF-8 is checked before either writing pass. Match the
            // managed default escaping for quotes, backslashes, NEL and
            // Unicode line/paragraph separators. Other UTF-8 stays intact.
            if(c=='"')append("\\\"");
            else if(c=='\\')append("\\\\");
            else if(value->substr(i,2)=="\xc2\x85"){append("\\u0085");++i;}
            else if(value->substr(i,3)=="\xe2\x80\xa8"){append("\\u2028");i+=2;}
            else if(value->substr(i,3)=="\xe2\x80\xa9"){append("\\u2029");i+=2;}
            else append(value->substr(i,1));
        }
        append("\"");
    }
    void number(std::size_t number) noexcept
    {
        // IDs are restricted to signed 32-bit nonnegative integers.
        std::array<char,20> decimal{};
        const auto n=std::to_chars(decimal.data(),decimal.data()+decimal.size(),number);
        append({decimal.data(),static_cast<std::size_t>(n.ptr-decimal.data())});
    }
    void object(const PanelBotInfoView& item) noexcept
    {
        append("{\"Id\":");
        if(item.id)number(*item.id);else append("null");
        append(",\"Name\":");quoted(item.name);
        append(",\"Server\":");quoted(item.server);
        append(",\"Status\":");number(static_cast<unsigned>(item.status));
        append("}");
    }
    [[nodiscard]] std::size_t size() const noexcept {return size_;}
private:
    char* data_;
    std::size_t size_=0;
};
inline bool valid(const PanelBotInfoView& item) noexcept
{
    if(item.name&&!bot_catalog_detail::valid_text(*item.name,128))return false;
    if(!bot_catalog_detail::valid_server(item.server))return false;
    if(item.status==PanelBotStatus::offline)
        return !item.id&&item.name&&!item.name->empty();
    return (item.status==PanelBotStatus::connecting||item.status==PanelBotStatus::connected)&&
        item.id&&*item.id<=static_cast<std::size_t>(std::numeric_limits<std::int32_t>::max());
}
template<class Emit>
BotJsonResult write(std::span<char> output,Emit emit) noexcept
{
    Writer measure;emit(measure);
    const auto needed=measure.size();
    if(output.size()<needed)return {BotJsonStatus::capacity,0,needed};
    Writer writer(output.data());emit(writer);
    return {BotJsonStatus::ready,writer.size(),needed};
}
}
// No terminator is appended; transmit only the returned byte count. No
// credentials or internal generation/transport handles are serialized.
// All borrowed inputs must remain stable and disjoint from output through
// both passes. These are offline body serializers, not authorization or HTTP.
[[nodiscard]] inline BotJsonResult serialize_bot_info(const PanelBotInfoView& item,
    std::span<char> output) noexcept
{
    if(!bot_json_detail::valid(item))return {};
    return bot_json_detail::write(output,[&](auto& writer){writer.object(item);});
}
template<std::size_t Capacity>
[[nodiscard]] BotJsonResult serialize_bot_list(const BotCatalog<Capacity>& catalog,
    std::span<char> output) noexcept
{
    if(catalog.status==BotCatalogStatus::unavailable)return {BotJsonStatus::unavailable};
    if(catalog.status!=BotCatalogStatus::ready||catalog.count>Capacity)return {};
    for(std::size_t i=0;i<catalog.count;++i)
        if(!bot_json_detail::valid(catalog.items[i]))return {};
    return bot_json_detail::write(output,[&](auto& writer){
        writer.append("[");
        for(std::size_t i=0;i<catalog.count;++i){
            if(i)writer.append(",");
            writer.object(catalog.items[i]);
        }
        writer.append("]");
    });
}
} // namespace mssv::ts
#endif
