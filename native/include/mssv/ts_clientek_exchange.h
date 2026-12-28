// Licensed under the Open Software License v. 3.0.
#ifndef MSSV_TS_CLIENTEK_EXCHANGE_H
#define MSSV_TS_CLIENTEK_EXCHANGE_H
#include "mssv/ts_reliable_send.h"
#include "mssv/ts_command_text.h"
#include <openssl/crypto.h>

namespace mssv::ts {
// Public bootstrap encryption is not authentication. Stage once, retry
// the exact bytes with a bounded deadline, and explicitly hand off to
// the session owner. No post-handoff retry or peer ACK trust is implied.
// Serialized owner; send callback must not reenter or retain the span.
class ClientEkExchange final {
public:
    static constexpr std::uint64_t retry_ms=1000,max_duration_ms=30000;
    ClientEkExchange()=default;
    ~ClientEkExchange() noexcept {reset();}
    ClientEkExchange(const ClientEkExchange&)=delete;
    ClientEkExchange& operator=(const ClientEkExchange&)=delete;
    void reset() noexcept
    {
        OPENSSL_cleanse(wire_.data(),wire_.size());size_=0;
        attempt_=last_=deadline_=next_=0;accepted_=false;
    }
    [[nodiscard]] bool active() const noexcept {return size_!=0;}
    [[nodiscard]] bool accepted() const noexcept {return active()&&accepted_;}
    [[nodiscard]] bool stage(std::uint64_t attempt,std::uint64_t now,
        std::uint64_t deadline,std::string_view command) noexcept
    {
        if(active()||!attempt||deadline<=now||deadline-now>max_duration_ms||
            command.size()>normal_outgoing_limit-mac_size-header_size(Direction::client_to_server))
            return false;
        ParsedCommandText p{};
        if(!parse_command_text(command,CommandTextKind::named,p)||p.name!="clientek"||
            p.row_count!=1||p.field_count!=2||p.option_count||
            !((p.fields[0].key=="ek"&&p.fields[1].key=="proof")||
              (p.fields[1].key=="ek"&&p.fields[0].key=="proof"))||
            p.fields[0].value.empty()||p.fields[1].value.empty())return false;
        const auto n=seal_bootstrap_packet(Direction::client_to_server,
            Header{1,0,Type::command,static_cast<std::uint8_t>(Flag::new_protocol)},
            {reinterpret_cast<const std::uint8_t*>(command.data()),command.size()},wire_);
        if(!n){reset();return false;}
        size_=*n;attempt_=attempt;last_=next_=now;deadline_=deadline;return true;
    }
    [[nodiscard]] std::optional<CommandIoSchedule> schedule(std::uint64_t attempt,
        std::uint64_t now) const noexcept
    {
        if(!active()||attempt!=attempt_)return std::nullopt;
        if(now<last_||now>=deadline_)return CommandIoSchedule{false,now};
        return CommandIoSchedule{now>=next_,now<next_?next_:deadline_};
    }
    [[nodiscard]] ReliablePoll poll(std::uint64_t attempt,std::uint64_t now,
        WireSendFunction send,void* context) noexcept
    {
        if(!active()||attempt!=attempt_)return ReliablePoll::failed;
        if(!send||now<last_||now>=deadline_){reset();return ReliablePoll::failed;}
        last_=now;
        if(now<next_)return ReliablePoll::wait;
        const auto result=send(context,std::span{wire_}.first(size_));
        if(result==WireSend::would_block)return ReliablePoll::blocked;
        if(result!=WireSend::accepted){reset();return ReliablePoll::failed;}
        accepted_=true;
        next_=now+std::min(retry_ms,deadline_-now);return ReliablePoll::sent;
    }
    // Local transport acceptance only. A blocked or stale attempt cannot
    // authorize activation. Failure on the current expired attempt clears it.
    [[nodiscard]] bool finish(std::uint64_t attempt,std::uint64_t now) noexcept
    {
        if(!active()||attempt!=attempt_)return false;
        if(now<last_||now>=deadline_){reset();return false;}
        last_=now;
        if(!accepted_)return false;
        reset();return true;
    }
private:
    std::array<std::uint8_t,normal_outgoing_limit> wire_{};
    std::size_t size_=0;
    std::uint64_t attempt_=0,last_=0,deadline_=0,next_=0;
    bool accepted_=false;
};
} // namespace mssv::ts
#endif
