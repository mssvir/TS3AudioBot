// TSLib contributors. Licensed under OSL-3.0.
// Owner-side Full client adapter over the existing authenticated transport.
// This never creates an independent sender, counter, or crypto session.
#pragma once
#include "mssv/ts_owned_connection.h"
#include "mssv/ts_base_requests.h"
#include "mssv/ts_client_events.h"
#include "mssv/ts_crypto_helpers.h"
#include <openssl/crypto.h>
namespace mssv::ts {
template<std::size_t SendCapacity=128,std::size_t AckCapacity=128>
class NativeFullClient {
public:
    using Transport=OwnedConnection<SendCapacity,AckCapacity>;
    using Time=typename Transport::Time;
    using Rows=std::vector<messages::Message>;
    using Result=CommandResult<Rows>;
    struct Completion{std::uint64_t token;Result result;};
private:
    Transport& transport_;
    NativeClientEvents events_{true};
    book::BookProjection book_;
    std::uint64_t attempt_=0,pending_=0;
    const messages::MessageSchema* response_schema_=nullptr;
    bool single_=false,dispatching_=false;
    std::optional<Completion> completion_;
    void complete(Result result){
        if(pending_)completion_.emplace(Completion{pending_,std::move(result)});
        pending_=0;response_schema_=nullptr;single_=false;
    }
    bool notify(std::string_view wire,const catalog::PermissionTransform* permission){
        ParsedCommandText p{};
        auto classified=classify_incoming_command(wire,p);
        if(classified.kind==IncomingCommandKind::unknown_notification)return true;
        if(classified.kind!=IncomingCommandKind::notification)return false;
        auto schema=messages::route(p.name,messages::Direction::to_client);if(!schema)return false;
        auto rows=messages::decode(wire,CommandTextKind::named,*schema,permission);
        return rows&&events_.dispatch(NativeNotification{classified.notification,std::move(*rows)},attempt_,&book_);
    }
public:
    explicit NativeFullClient(Transport& transport):transport_(transport){}
    NativeFullClient(const NativeFullClient&)=delete;
    NativeFullClient& operator=(const NativeFullClient&)=delete;
    NativeClientEvents& events()noexcept{return events_;}
    const book::BookProjection& book_view()const noexcept{return book_;}
    bool connected()const noexcept{return attempt_&&transport_.attempt()==attempt_&&transport_.ready();}
    bool connecting()const noexcept{return attempt_&&transport_.attempt()==attempt_&&!transport_.ready();}
    // The transport owner starts the handshake using the identity and
    // independently admitted server pin. This adapter follows that attempt.
    bool attach(std::uint64_t attempt){
        if(dispatching_||attempt_||pending_||completion_||!attempt||transport_.attempt()!=attempt||!book_.begin(attempt))return false;
        attempt_=attempt;return true;
    }
    // Only the existing single-row tracked request lane is supported.
    // Hybrid notifications require request-specific correlation; never
    // complete a request merely because an event has a matching type.
    TrackedSendResult submit(const NativeBaseRequest& request,std::uint64_t token,Time now,std::uint64_t timeout,std::span<char> scratch){
        if(dispatching_||!connected())return {TrackedSendStatus::not_ready,{}};
        if(pending_||completion_)return {TrackedSendStatus::busy,{}};
        if(!token||request.notification)return {TrackedSendStatus::rejected,{}};
        auto wire=request.command.serialize();if(!wire)return {TrackedSendStatus::rejected,{}};
        struct Wipe{std::string& value;~Wipe(){if(!value.empty())OPENSSL_cleanse(value.data(),value.size());}} wipe{*wire};
        ParsedCommandText parsed{};
        if(!parse_command_text(*wire,CommandTextKind::named,parsed)||parsed.row_count>1||parsed.option_count)
            return {TrackedSendStatus::rejected,{}};
        std::vector<std::string> values;std::vector<CommandField> fields;
        values.reserve(parsed.field_count);fields.reserve(parsed.field_count);
        struct WipeFields{std::vector<std::string>& values;~WipeFields(){for(auto& v:values)if(!v.empty())OPENSSL_cleanse(v.data(),v.size());}} wipe_fields{values};
        for(std::size_t i=0;i<parsed.field_count;++i){
            auto& field=parsed.fields[i];auto value=messages::decode_detail::unescape(field.value);
            if(!value)return {TrackedSendStatus::rejected,{}};values.push_back(std::move(*value));
            fields.push_back({field.key,values.back()});
        }
        auto staged=transport_.request(attempt_,now,parsed.name,fields,token,timeout,scratch);
        if(staged.status==TrackedSendStatus::staged){pending_=token;response_schema_=request.response;single_=request.single;}
        return staged;
    }
    // Drain exactly one admitted ordered command message. Caller supplies
    // separate scratch buffers, sized for its configured maximum message.
    SessionGateOutput drain(Time now,Type lane,std::span<std::uint8_t> assembled,std::span<std::uint8_t> text,
        const catalog::PermissionTransform* permission=nullptr){
        if(dispatching_||!attempt_)return SessionGateOutput::invalid;
        dispatching_=true;struct Reset{bool& flag;~Reset(){flag=false;}} reset{dispatching_};
        auto msg=transport_.take(attempt_,now,lane,assembled,text);
        if(msg.status==SessionGateOutput::failed){complete(Result::failure(NativeCommandFailure::connection_closed()));return msg.status;}
        if(msg.status!=SessionGateOutput::confirmed&&msg.status!=SessionGateOutput::application)return msg.status;
        if(msg.size>text.size())return SessionGateOutput::invalid;
        std::string_view wire(reinterpret_cast<const char*>(text.data()),msg.size);
        if(msg.response){
            auto& answer=*msg.response;
            if(answer.kind==ResponseInput::body)return msg.status;
            if(answer.kind==ResponseInput::completed){
                if(!pending_||!answer.request||answer.request->token!=pending_||!answer.error)return SessionGateOutput::invalid;
                auto error=NativeCommandFailure::from_wire(*answer.error,permission);
                if(!error)complete(Result::failure(NativeCommandFailure::parser()));
                else if(!error->ok())complete(Result::failure(std::move(*error)));
                else if(!response_schema_)complete(Result::success({}));
                else{
                    auto rows=messages::decode(answer.body,CommandTextKind::response,*response_schema_,permission);
                    if(!rows)complete(Result::failure(NativeCommandFailure::parser()));
                    else if(single_&&rows->empty())complete(Result::failure(NativeCommandFailure::no_result()));
                    else{if(single_)rows->resize(1);complete(Result::success(std::move(*rows)));}
                }
                return msg.status;
            }
            if(answer.kind!=ResponseInput::unrelated)return msg.status;
        }
        return notify(wire,permission)?msg.status:SessionGateOutput::invalid;
    }
    std::optional<Completion> take_completion(){
        if(dispatching_)return {};auto out=std::move(completion_);completion_.reset();return out;
    }
    // Call only after transport owner has retired the attempt; abandoned
    // transport requests remain the transport owner's cleanup obligation.
    bool detach(std::uint64_t attempt){
        if(dispatching_||attempt!=attempt_||!attempt_||transport_.attempt()==attempt_)return false;
        if(pending_)complete(Result::failure(NativeCommandFailure::connection_closed()));
        (void)book_.close(attempt_);attempt_=0;return true;
    }
};
}
