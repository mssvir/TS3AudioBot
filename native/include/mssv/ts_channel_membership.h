// Licensed under the Open Software License v. 3.0.
#ifndef MSSV_TS_CHANNEL_MEMBERSHIP_H
#define MSSV_TS_CHANNEL_MEMBERSHIP_H
#include "mssv/ts_command_response.h"

namespace mssv::ts {
// Point-in-time membership evidence, not a permission grant or durable
// authorization. The owner must use the authenticated ordered response
// to its own clientinfo request, with the same epoch and request token.
// It must separately stop audio on channel changes/disconnects.
[[nodiscard]] inline bool verify_self_channel_snapshot(
    const ResponseResult& response,std::uint64_t token,std::uint64_t expected_channel,
    std::string_view expected_uid) noexcept
{
    if(!token||!expected_channel||expected_uid.size()!=28||
        response.kind!=ResponseInput::completed||!response.request||
        response.request->token!=token||!response.error||!response.error->ok())
        return false;
    ParsedCommandText parsed{};
    if(!parse_command_text(response.body,CommandTextKind::response,parsed)||
        parsed.row_count!=1||parsed.option_count)return false;
    std::uint64_t channel=0;
    bool uid_matches=false;
    for(std::size_t i=0;i<parsed.field_count;++i){
        const auto& field=parsed.fields[i];
        if(field.key=="cid"){
            const auto v=std::from_chars(field.value.data(),
                field.value.data()+field.value.size(),channel);
            if(v.ec!=std::errc{}||v.ptr!=field.value.data()+field.value.size()||!channel)
                return false;
        }else if(field.key=="client_unique_identifier"){
            std::array<char,28> uid{};
            const auto n=unescape_command_value(field.value,uid);
            uid_matches=n&&*n==uid.size()&&std::string_view(uid.data(),uid.size())==expected_uid;
        }
    }
    return channel==expected_channel&&uid_matches;
}
} // namespace mssv::ts
#endif
