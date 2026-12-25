// Licensed under the Open Software License v. 3.0.
#ifndef MSSV_TS_TEXT_MESSAGE_H
#define MSSV_TS_TEXT_MESSAGE_H
#include "mssv/ts_command_error.h"

namespace mssv::ts {
enum class TextMessageTarget : std::uint8_t { private_client=1,channel=2,server=3 };
// Minimal typed view of TSLib's generated TextMessage notification.
// Strings remain escaped and borrow wire. Never log or retain them
// implicitly. Authentication and command permissions belong to the owner.
struct TextMessageView {
    std::uint16_t invoker_id=0;
    TextMessageTarget target_mode=TextMessageTarget::private_client;
    std::string_view invoker_name{},message{};
    std::optional<std::string_view> invoker_uid,return_code;
    std::optional<std::uint16_t> target_client_id;
};
[[nodiscard]] inline std::optional<TextMessageView> parse_text_message(
    std::string_view wire) noexcept
{
    ParsedCommandText parsed{};
    if(!parse_command_text(wire,CommandTextKind::named,parsed)||
        parsed.name!="notifytextmessage"||parsed.row_count!=1||parsed.option_count!=0)
        return std::nullopt;
    TextMessageView result{};
    bool has_name=false,has_message=false,has_mode=false;
    for(std::size_t i=0;i<parsed.field_count;++i){
        const auto& f=parsed.fields[i];
        if(f.key=="invokerid"||f.key=="target"){
            const auto v=command_detail::decimal_u32(f.value);
            if(!v||*v>std::numeric_limits<std::uint16_t>::max())return std::nullopt;
            if(f.key=="invokerid")result.invoker_id=static_cast<std::uint16_t>(*v);
            else result.target_client_id=static_cast<std::uint16_t>(*v);
        }else if(f.key=="targetmode"){
            const auto v=command_detail::decimal_u32(f.value);
            if(!v||*v<1||*v>3)return std::nullopt;
            result.target_mode=static_cast<TextMessageTarget>(*v);has_mode=true;
        }else if(f.key=="invokername"){
            result.invoker_name=f.value;has_name=true;
        }else if(f.key=="msg"){
            result.message=f.value;has_message=true;
        }else if(f.key=="invokeruid")result.invoker_uid=f.value;
        else if(f.key=="return_code")result.return_code=f.value;
    }
    // Deliberately stricter than managed default-initialized fields.
    // The target ID is optional in the managed schema, including private
    // messages. Do not infer the destination or sender's permissions.
    if(!result.invoker_id||!has_name||!has_message||!has_mode)return std::nullopt;
    return result;
}
} // namespace mssv::ts
#endif
