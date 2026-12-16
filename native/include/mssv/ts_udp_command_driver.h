// Licensed under the Open Software License v. 3.0.
#ifndef MSSV_TS_UDP_COMMAND_DRIVER_H
#define MSSV_TS_UDP_COMMAND_DRIVER_H
#include "mssv/ts_client_command_session.h"
#include "mssv/ts_udp_socket.h"

namespace mssv::ts {
enum class UdpCommandInput { would_block,ignored,admitted,duplicate,invalid,stale,failed };
// Linux single-owner connected UDP adapter. The same socket is used for
// externally driven initial bootstrap and the post-key command session.
// Kernel endpoint filtering is NOT peer authentication. External owner
// must establish independent trust and fresh keys; no DNS, handshake
// orchestration, voice/ping receive, or event-loop registration here.
// No internal polling loop or threads; each I/O call handles one datagram.
// fd() is borrowed solely for readiness registration; never close,
// reconnect, read or write it externally.
template<std::size_t SendCapacity=128,std::size_t AckCapacity=128>
class UdpCommandDriver final {
public:
    explicit UdpCommandDriver(std::span<char> body_storage) noexcept
        :session_(body_storage){}
    [[nodiscard]] int fd() const noexcept {return socket_.fd();}
    [[nodiscard]] bool ready() const noexcept {return session_.ready();}
    [[nodiscard]] std::uint64_t epoch() const noexcept {return session_.epoch();}
    [[nodiscard]] std::optional<CommandRequest> take_abandoned() noexcept
    {return session_.take_abandoned();}
    [[nodiscard]] int open(const sockaddr* peer,socklen_t length) noexcept
    {
        if(session_.active())return EALREADY;
        return socket_.open(peer,length);
    }
    void close_bootstrap() noexcept
    {if(!session_.active())socket_.close();}
    [[nodiscard]] UdpSocket::Result bootstrap_send(std::span<const std::uint8_t> raw) noexcept
    {
        if(session_.active())return {UdpSocket::State::invalid,0,EBUSY};
        const auto result=socket_.send(raw);
        if(result.state==UdpSocket::State::failed)socket_.close();
        return result;
    }
    [[nodiscard]] UdpSocket::Result bootstrap_receive(std::span<std::uint8_t> raw) noexcept
    {
        if(session_.active())return {UdpSocket::State::invalid,0,EBUSY};
        const auto result=socket_.receive(raw);
        if(result.state==UdpSocket::State::failed)socket_.close();
        return result;
    }
    // Called only after external bootstrap completes on THIS socket.
    // Modern mode requires clientek already committed externally.
    // Failure closes the endpoint; no retry with the old negotiated key.
    [[nodiscard]] std::optional<std::uint64_t> begin_trusted(ClientHandshakeMode mode,
        std::uint64_t now,std::uint64_t deadline,std::span<const std::uint8_t> alpha,
        std::span<const std::uint8_t> beta,std::span<const std::uint8_t> shared,
        std::string_view clientinit) noexcept
    {
        if(fd()<0||session_.active())return std::nullopt;
        const auto result=session_.begin_trusted(mode,now,deadline,alpha,beta,shared,clientinit);
        if(!result)socket_.close();
        return result;
    }
    [[nodiscard]] bool close(std::uint64_t id) noexcept
    {
        if(!session_.close(id))return false;
        socket_.close();return true;
    }
    // Post-key readiness only; external bootstrap has separate timers.
    // Do not register POLLOUT unconditionally for a UDP socket.
    [[nodiscard]] std::optional<CommandIoSchedule> schedule(std::uint64_t id,
        std::uint64_t now) const noexcept
    {return matches(id)?session_.schedule(id,now):std::nullopt;}
    [[nodiscard]] ReliablePoll poll_send(std::uint64_t id,std::uint64_t now) noexcept
    {
        if(!matches(id))return ReliablePoll::failed;
        const auto result=session_.poll(id,now,send_wire,&socket_);
        if(result==ReliablePoll::failed){(void)session_.close(id);socket_.close();}
        return result;
    }
    // Require full disjoint buffers so truncated UDP input is consumed
    // and discarded without leaking partial data to the command decoder.
    // Invalid caller storage does not consume any datagram.
    [[nodiscard]] UdpCommandInput receive_one(std::uint64_t id,std::uint64_t now,
        std::span<std::uint8_t> raw,std::span<std::uint8_t> scratch) noexcept
    {
        using R=UdpCommandInput;using S=UdpSocket::State;
        if(!matches(id))return R::stale;
        if(!session_.check_time(id,now)){socket_.close();return R::failed;}
        if(raw.size()<receive_buffer_limit||scratch.size()<receive_buffer_limit||
            byte_spans_overlap(raw.first(receive_buffer_limit),scratch.first(receive_buffer_limit)))
            return R::invalid;
        const auto received=socket_.receive(raw.first(receive_buffer_limit));
        if(received.state==S::would_block)return R::would_block;
        if(received.state==S::truncated||received.state==S::invalid)return R::ignored;
        if(received.state!=S::ok){(void)close(id);return R::failed;}
        const auto result=session_.receive(id,now,raw.first(received.size),scratch.first(receive_buffer_limit));
        if(!session_.active()){socket_.close();return R::failed;}
        switch(result){
        case CommandSessionInput::admitted:return R::admitted;
        case CommandSessionInput::duplicate:return R::duplicate;
        case CommandSessionInput::ignored:return R::ignored;
        case CommandSessionInput::stale:return R::stale;
        case CommandSessionInput::failed:(void)close(id);return R::failed;
        }
        (void)close(id);return R::failed;
    }
    [[nodiscard]] TrackedSendResult request(std::uint64_t id,std::uint64_t now,
        std::string_view command,std::span<const CommandField> fields,
        std::uint64_t token,std::uint64_t timeout,std::span<char> scratch) noexcept
    {
        if(!matches(id))return {TrackedSendStatus::not_ready,{}};
        const auto result=session_.request(id,now,command,fields,token,timeout,scratch);
        if(!session_.active())socket_.close();
        return result;
    }
    [[nodiscard]] CommandSessionMessage take(std::uint64_t id,std::uint64_t now,Type lane,
        std::span<std::uint8_t> assembled,std::span<std::uint8_t> text) noexcept
    {
        if(!matches(id))return {};
        const auto result=session_.take(id,now,lane,assembled,text);
        if(!session_.active())socket_.close();
        return result;
    }
private:
    [[nodiscard]] bool matches(std::uint64_t id) const noexcept
    {return fd()>=0&&session_.active()&&id==epoch();}
    static WireSend send_wire(void* context,std::span<const std::uint8_t> raw) noexcept
    {
        const auto result=static_cast<UdpSocket*>(context)->send(raw);
        if(result.state==UdpSocket::State::ok)return WireSend::accepted;
        if(result.state==UdpSocket::State::would_block)return WireSend::would_block;
        return WireSend::fatal;
    }
    UdpSocket socket_;
    ClientCommandSession<SendCapacity,AckCapacity> session_;
};
} // namespace mssv::ts
#endif
