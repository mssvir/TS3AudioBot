// Licensed under the Open Software License v. 3.0.
#ifndef MSSV_TS_COMMAND_RESPONSE_H
#define MSSV_TS_COMMAND_RESPONSE_H
#include "mssv/ts_command_requests.h"
#include "mssv/ts_notification.h"
#include <charconv>

namespace mssv::ts {
enum class ResponsePhase { idle,reserved,waiting,desynchronized };
enum class ResponseInput { unrelated,body,completed,unsolicited,expired,invalid,desynchronized };
struct PreparedRequest {CommandRequest request;std::size_t wire_size;};
struct ResponseResult {
    ResponseInput kind;
    std::optional<CommandRequest> request{};
    std::optional<CommandErrorView> error{};
    std::string_view body{};
};
// Exclusive ordered command lane for one authenticated session. Response
// bodies carry no return_code, so do not multiplex other tracked commands
// on this lane. Caller-owned storage must outlive the object, be disjoint
// from command/input buffers, and be protected/wiped by its owner.
// No socket, timer thread, notification dispatch or authentication here.
class CommandResponse final {
public:
    explicit CommandResponse(std::span<char> body_storage) noexcept
        :storage_(body_storage.first(std::min(body_storage.size(),command_text_limit))){}
    CommandResponse(const CommandResponse&)=delete;
    CommandResponse& operator=(const CommandResponse&)=delete;
    [[nodiscard]] ResponsePhase phase() const noexcept {return phase_;}
    [[nodiscard]] std::optional<std::uint64_t> deadline() const noexcept
    {return current_?std::optional<std::uint64_t>{current_->deadline_ms}:std::nullopt;}
    [[nodiscard]] std::optional<PreparedRequest> prepare(std::string_view command,
        std::span<const CommandField> fields,std::uint64_t token,std::uint64_t now_ms,
        std::uint64_t timeout_ms,std::span<char> wire) noexcept
    {
        if(phase_!=ResponsePhase::idle)return std::nullopt;
        const auto request=requests_.reserve(token,now_ms,timeout_ms);
        if(!request)return std::nullopt;
        const auto size=build_tracked_command(command,fields,request->code,wire);
        if(!size){(void)requests_.cancel(request->code);return std::nullopt;}
        clientinfo_target_=0;
        if(command=="clientinfo"&&fields.size()==1&&fields.front().key=="clid")
            clientinfo_target_=client_id(fields.front().value);
        body_size_=0;has_body_=false;current_=request;phase_=ResponsePhase::reserved;
        return PreparedRequest{*request,*size};
    }
    // Call once the command is irrevocably admitted to the ordered
    // transport. Cancel only if it is guaranteed never to reach the peer.
    [[nodiscard]] bool mark_admitted() noexcept
    {
        if(phase_!=ResponsePhase::reserved)return false;
        phase_=ResponsePhase::waiting;return true;
    }
    [[nodiscard]] std::optional<CommandRequest> cancel_unsent() noexcept
    {
        if(phase_!=ResponsePhase::reserved||!current_)return std::nullopt;
        const auto request=requests_.cancel(current_->code);
        current_.reset();phase_=ResponsePhase::idle;return request;
    }
    // A timed-out admitted request can still produce untagged bodies;
    // do not reuse this lane until a new connection is established.
    [[nodiscard]] std::optional<CommandRequest> expire(std::uint64_t now_ms) noexcept
    {
        if(!current_||now_ms<current_->deadline_ms)return std::nullopt;
        if(phase_==ResponsePhase::reserved)return cancel_unsent();
        if(phase_!=ResponsePhase::waiting)return std::nullopt;
        return poison();
    }
    // Call only with ordered, authenticated, replay-admitted records.
    // Error views borrow wire; the successful body borrows storage until
    // the next preparation/reset. Copy both synchronously if needed.
    [[nodiscard]] ResponseResult receive(std::string_view wire,std::uint64_t now_ms) noexcept
    {
        if(phase_==ResponsePhase::desynchronized)return {ResponseInput::desynchronized};
        if(phase_==ResponsePhase::waiting&&current_&&now_ms>=current_->deadline_ms)
            return {ResponseInput::expired,poison()};
        ParsedCommandText parsed{};
        const auto kind=classify_incoming_command(wire,parsed).kind;
        if(kind==IncomingCommandKind::notification||kind==IncomingCommandKind::unknown_notification){
            // TeaSpeak sends the clientinfo row as an untagged notification.
            // Normalize it only for the admitted request for that client.
            // The matching terminal return_code still completes the request.
            if(!is_clientinfo_reply(parsed))return {ResponseInput::unrelated};
            command_detail::skip_spaces(wire);
            wire.remove_prefix(parsed.name.size());
            command_detail::skip_spaces(wire);
        }else if(kind==IncomingCommandKind::invalid){
            return phase_==ResponsePhase::waiting?ResponseResult{ResponseInput::desynchronized,poison()}:
                ResponseResult{ResponseInput::invalid};
        }else if(kind==IncomingCommandKind::command_error){
            const auto error=parse_command_error(wire);
            if(!error)return phase_==ResponsePhase::waiting?
                ResponseResult{ResponseInput::desynchronized,poison()}:ResponseResult{ResponseInput::invalid};
            if(!error->return_code)return {ResponseInput::unsolicited,{},error};
            if(phase_!=ResponsePhase::waiting)return {ResponseInput::invalid};
            const auto result=requests_.complete(*error,now_ms);
            if(result.kind!=RequestCompletionKind::completed)return {ResponseInput::desynchronized,poison()};
            current_.reset();phase_=ResponsePhase::idle;
            const auto body=error->ok()&&has_body_&&body_size_?
                std::string_view(storage_.data(),body_size_):std::string_view{};
            body_size_=0;has_body_=false;
            return {ResponseInput::completed,result.request,error,body};
        }
        // Managed retains one last response record. Reject a second body
        // rather than silently overwrite potentially unrelated data.
        if(phase_!=ResponsePhase::waiting||has_body_||wire.size()>storage_.size())
            return {ResponseInput::desynchronized,poison()};
        if(!wire.empty())std::copy(wire.begin(),wire.end(),storage_.begin());
        body_size_=wire.size();has_body_=true;return {ResponseInput::body};
    }
    // Called after old transport is closed and cannot deliver more data.
    // Return the abandoned request so the owner can complete its waiter.
    [[nodiscard]] std::optional<CommandRequest> reset_disconnected() noexcept
    {
        const auto request=requests_.drain_one();
        (void)requests_.reset_new_session();current_.reset();
        phase_=ResponsePhase::idle;body_size_=0;has_body_=false;return request;
    }
private:
    [[nodiscard]] static std::uint16_t client_id(std::string_view text) noexcept
    {
        if(text.empty())return 0;
        std::uint16_t id=0;
        const auto end=text.data()+text.size();
        const auto result=std::from_chars(text.data(),end,id);
        return result.ec==std::errc{}&&result.ptr==end?id:0;
    }
    [[nodiscard]] bool is_clientinfo_reply(const ParsedCommandText& parsed) const noexcept
    {
        if(phase_!=ResponsePhase::waiting||!clientinfo_target_||
            parsed.name!="notifyclientinfo"||parsed.row_count!=1)return false;
        std::uint16_t client=0;
        for(std::size_t i=0;i<parsed.field_count;++i){
            const auto& field=parsed.fields[i];
            if(field.key=="return_code")return false;
            if(field.key=="clid")client=client_id(field.value);
        }
        return client==clientinfo_target_;
    }
    std::optional<CommandRequest> poison() noexcept
    {
        const auto request=requests_.drain_one();
        current_.reset();phase_=ResponsePhase::desynchronized;body_size_=0;has_body_=false;
        return request;
    }
    std::span<char> storage_;
    CommandRequests<1> requests_;
    std::optional<CommandRequest> current_;
    ResponsePhase phase_=ResponsePhase::idle;
    std::size_t body_size_=0;
    std::uint16_t clientinfo_target_=0;
    bool has_body_=false;
};
} // namespace mssv::ts
#endif
