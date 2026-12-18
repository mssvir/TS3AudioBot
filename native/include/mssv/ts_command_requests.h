// Licensed under the Open Software License v. 3.0.
#ifndef MSSV_TS_COMMAND_REQUESTS_H
#define MSSV_TS_COMMAND_REQUESTS_H
#include "mssv/ts_command_error.h"

namespace mssv::ts {
struct CommandRequest {
    std::uint32_t code=0;
    std::uint64_t token=0,deadline_ms=0;
};
enum class RequestCompletionKind { unsolicited, invalid_code, unmatched, expired, completed };
struct RequestCompletion {
    RequestCompletionKind kind;
    std::optional<CommandRequest> request{};
};
// Serialized owner, one authenticated session. Fixed capacity; no code
// reuse within a session, including cancelled/expired requests. Reset only
// after disconnect and draining outstanding requests. Never retain views
// into an incoming message. Tokens are opaque caller-owned handles.
template<std::size_t Capacity=32>
class CommandRequests final {
    static_assert(Capacity>0&&Capacity<=256);
public:
    [[nodiscard]] std::size_t size() const noexcept {return count_;}
    [[nodiscard]] std::optional<CommandRequest> reserve(
        std::uint64_t token,std::uint64_t now_ms,std::uint64_t timeout_ms) noexcept
    {
        if(count_==Capacity||next_==std::numeric_limits<std::uint32_t>::max()||
            timeout_ms==0||timeout_ms>std::numeric_limits<std::uint64_t>::max()-now_ms)
            return std::nullopt;
        for(const auto& item:items_)if(item&&item->token==token)return std::nullopt;
        for(auto& item:items_)if(!item){
            item=CommandRequest{++next_,token,now_ms+timeout_ms};++count_;return item;
        }
        return std::nullopt;
    }
    // Cancel if command admission fails. A consumed code is never recycled.
    [[nodiscard]] std::optional<CommandRequest> cancel(std::uint32_t code) noexcept
    {
        for(auto& item:items_)if(item&&item->code==code){
            const auto result=item;item.reset();--count_;return result;
        }
        return std::nullopt;
    }
    [[nodiscard]] std::optional<CommandRequest> expire_one(std::uint64_t now_ms) noexcept
    {
        for(auto& item:items_)if(item&&now_ms>=item->deadline_ms){
            const auto result=item;item.reset();--count_;return result;
        }
        return std::nullopt;
    }
    [[nodiscard]] std::optional<CommandRequest> drain_one() noexcept
    {
        for(auto& item:items_)if(item){
            const auto result=item;item.reset();--count_;return result;
        }
        return std::nullopt;
    }
    [[nodiscard]] bool reset_new_session() noexcept
    {
        if(count_!=0)return false;
        next_=0;return true;
    }
    // Only call for an authenticated, validated error record. Native
    // generates canonical decimal return codes; noncanonical echoes never
    // complete a request. Unmatched/unsolicited errors leave slots intact.
    [[nodiscard]] RequestCompletion complete(const CommandErrorView& error,
        std::uint64_t now_ms) noexcept
    {
        if(!error.return_code)return {RequestCompletionKind::unsolicited,{}};
        const auto text=*error.return_code;
        const auto code=command_detail::decimal_u32(text);
        if(!code||*code==0||text.front()=='0')return {RequestCompletionKind::invalid_code,{}};
        const auto request=cancel(*code);
        if(!request)return {RequestCompletionKind::unmatched,{}};
        return {now_ms>=request->deadline_ms?RequestCompletionKind::expired:
            RequestCompletionKind::completed,request};
    }
private:
    std::array<std::optional<CommandRequest>,Capacity> items_{};
    std::uint32_t next_=0;
    std::size_t count_=0;
};
// Append one generated return_code to a single-row request. Existing
// serializer rejects duplicate keys, invalid input and insufficient space.
[[nodiscard]] inline std::optional<std::size_t> build_tracked_command(
    std::string_view command,std::span<const CommandField> fields,
    std::uint32_t code,std::span<char> out) noexcept
{
    if(code==0||fields.size()>=command_field_limit)return std::nullopt;
    std::array<char,10> digits{};
    const auto converted=std::to_chars(digits.data(),digits.data()+digits.size(),code);
    if(converted.ec!=std::errc{})return std::nullopt;
    std::array<CommandField,command_field_limit> all{};
    std::copy(fields.begin(),fields.end(),all.begin());
    all[fields.size()]={"return_code",{digits.data(),static_cast<std::size_t>(converted.ptr-digits.data())}};
    return build_command_text(command,std::span{all}.first(fields.size()+1),out);
}
} // namespace mssv::ts
#endif
