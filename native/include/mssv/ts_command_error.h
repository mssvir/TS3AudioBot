// Licensed under the Open Software License v. 3.0.
#ifndef MSSV_TS_COMMAND_ERROR_H
#define MSSV_TS_COMMAND_ERROR_H
#include "mssv/ts_command_text.h"
#include <charconv>
#include <cstdint>
#include <limits>

namespace mssv::ts {
// Borrowed escaped strings retain the input lifetime and distinguish
// absent optional fields from present empty fields. Permission numbers
// are wire IDs, not names: translation belongs to the session owner.
struct CommandErrorView {
    std::uint32_t id=0;
    std::string_view message{};
    std::optional<std::string_view> extra_message,return_code;
    std::optional<std::uint16_t> failed_permission_id;
    [[nodiscard]] bool ok() const noexcept {return id==0;}
};
namespace command_detail {
// Require the entire unsigned decimal token, not just a numeric prefix.
[[nodiscard]] inline std::optional<std::uint32_t> decimal_u32(std::string_view value) noexcept
{
    if(value.empty())return std::nullopt;
    std::uint32_t number=0;
    const auto end=value.data()+value.size();
    const auto result=std::from_chars(value.data(),end,number,10);
    if(result.ec!=std::errc{}||result.ptr!=end)return std::nullopt;
    return number;
}
}
// Parse one named error record from TSLib's CommandError definition.
// Require explicit id and msg, reject rows/options and malformed numeric
// values. Ignore unknown well-formed fields for forward compatibility.
// Return code is opaque (including an explicitly empty code); correlation
// policy and authenticated packet admission are separate. No routing,
// permission translation, logging or state mutation here.
[[nodiscard]] inline std::optional<CommandErrorView> parse_command_error(
    std::string_view wire) noexcept
{
    ParsedCommandText parsed{};
    if(!parse_command_text(wire,CommandTextKind::named,parsed)||parsed.name!="error"||
        parsed.row_count!=1||parsed.option_count!=0)return std::nullopt;
    CommandErrorView error{};
    bool has_id=false,has_message=false;
    for(std::size_t i=0;i<parsed.field_count;++i){
        const auto& field=parsed.fields[i];
        if(field.key=="id"){
            const auto number=command_detail::decimal_u32(field.value);
            if(!number)return std::nullopt;
            error.id=*number;has_id=true;
        }else if(field.key=="msg"){
            error.message=field.value;has_message=true;
        }else if(field.key=="extra_msg"){
            error.extra_message=field.value;
        }else if(field.key=="return_code"){
            error.return_code=field.value;
        }else if(field.key=="failed_permid"){
            const auto number=command_detail::decimal_u32(field.value);
            if(!number||*number>std::numeric_limits<std::uint16_t>::max())return std::nullopt;
            error.failed_permission_id=static_cast<std::uint16_t>(*number);
        }
    }
    if(!has_id||!has_message)return std::nullopt;
    return error;
}
} // namespace mssv::ts
#endif
