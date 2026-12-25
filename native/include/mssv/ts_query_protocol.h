// TSLib contributors. Licensed under OSL-3.0.
// Serialized ServerQuery byte-stream protocol. TCP/TLS/SSH admission and
// actual nonblocking socket operations belong to the transport owner.
#pragma once
#include "mssv/ts_command_builder.h"
#include "mssv/ts_command_results.h"
#include <limits>
#include <functional>
#include <openssl/crypto.h>
namespace mssv::ts {
class NativeQueryProtocol {
public:
    enum class State {closed,greeting,welcome,ready,failed};
    struct Completion {std::uint64_t token;CommandResult<std::string> result;};
    using Notification=std::function<void(const NativeNotification&)>;
private:
    State state_=State::closed;
    std::uint64_t epoch_=0,token_=0,deadline_=0,last_=0;
    std::string input_,output_,body_;
    std::size_t written_=0;
    std::optional<Completion> completion_;
    bool running_=false;
    void finish(CommandResult<std::string> result){
        if(token_)completion_.emplace(Completion{token_,std::move(result)});
        token_=deadline_=0;if(!output_.empty())OPENSSL_cleanse(output_.data(),output_.size());output_.clear();body_.clear();written_=0;
    }
    bool fail(NativeCommandFailure error){
        state_=State::failed;input_.clear();finish(CommandResult<std::string>::failure(std::move(error)));return false;
    }
    bool line(std::string_view text,const Notification& notify,const catalog::PermissionTransform* permission){
        if(state_==State::greeting){
            if(text!="TS3")return false;state_=State::welcome;return true;
        }
        if(state_==State::welcome){if(!text.empty())state_=State::ready;return true;}
        if(state_!=State::ready)return false;
        if(text.empty())return true;
        ParsedCommandText parsed{};
        auto classified=classify_incoming_command(text,parsed);
        if(classified.kind==IncomingCommandKind::notification){
            auto schema=messages::route(parsed.name,messages::Direction::to_client);if(!schema)return false;
            auto rows=messages::decode(text,CommandTextKind::named,*schema,permission);if(!rows)return false;
            if(notify)notify(NativeNotification{classified.notification,std::move(*rows)});
            return true;
        }
        if(classified.kind==IncomingCommandKind::unknown_notification)return text.starts_with("notify");
        if(!token_||written_!=output_.size())return false;
        if(classified.kind==IncomingCommandKind::command_error){
            auto error=parse_command_error(text);if(!error)return false;
            auto decoded=NativeCommandFailure::from_wire(*error,permission);if(!decoded)return false;
            if(decoded->ok())finish(CommandResult<std::string>::success(std::move(body_)));
            else finish(CommandResult<std::string>::failure(std::move(*decoded)));
            return true;
        }
        if(classified.kind!=IncomingCommandKind::response||!body_.empty()||text.size()>command_text_limit)return false;
        body_=text;return true;
    }
    bool observe(std::uint64_t now)noexcept{if(now<last_)return false;last_=now;return true;}
public:
    ~NativeQueryProtocol(){if(!output_.empty())OPENSSL_cleanse(output_.data(),output_.size());}
    NativeQueryProtocol()=default;
    NativeQueryProtocol(const NativeQueryProtocol&)=delete;
    NativeQueryProtocol& operator=(const NativeQueryProtocol&)=delete;
    State state()const noexcept{return state_;}
    bool begin(std::uint64_t epoch,std::uint64_t now){
        if(running_||state_!=State::closed||!epoch||epoch<=epoch_||completion_||!observe(now))return false;
        epoch_=epoch;state_=State::greeting;input_.clear();return true;
    }
    bool submit(std::uint64_t epoch,std::uint64_t token,const TsCommandBuilder& command,std::uint64_t now,std::uint64_t timeout){
        if(running_||state_!=State::ready||epoch!=epoch_||!token||token_||completion_||!observe(now)||
            !timeout||timeout>60000||timeout>std::numeric_limits<std::uint64_t>::max()-now)return false;
        auto wire=command.serialize();if(!wire||wire->find_first_of("\r\n")!=wire->npos)return false;
        output_=std::move(*wire);output_+='\n';written_=0;token_=token;deadline_=now+timeout;return true;
    }
    std::string_view pending_write()const noexcept{return std::string_view(output_).substr(written_);}
    bool sent(std::uint64_t epoch,std::size_t count,std::uint64_t now){
        if(running_||epoch!=epoch_||!token_||!observe(now)||now>=deadline_||count>output_.size()-written_)return false;
        written_+=count;return true;
    }
    // Query sends LFCR on the wire, while some compatible endpoints send
    // CRLF. Strip either separator, not payload bytes inside a line.
    bool feed(std::uint64_t epoch,std::string_view bytes,std::uint64_t now,const Notification& notify={},
        const catalog::PermissionTransform* permission=nullptr){
        if(running_||epoch!=epoch_||state_==State::closed||state_==State::failed||!observe(now))return false;
        if(token_&&now>=deadline_)return fail(NativeCommandFailure::timeout());
        if(bytes.size()>65536)return fail(NativeCommandFailure::parser());
        running_=true;struct Reset{bool& flag;~Reset(){flag=false;}} reset{running_};
        try{
            for(char c:bytes){
                if(c=='\r'||c=='\n'){
                    if(!input_.empty()){auto text=std::move(input_);input_.clear();if(!line(text,notify,permission))return fail(NativeCommandFailure::parser());}
                    continue;
                }
                if(!c||input_.size()>=command_text_limit)return fail(NativeCommandFailure::parser());
                input_+=c;
            }
        }catch(...){return fail(NativeCommandFailure::parser());}
        return true;
    }
    bool check_time(std::uint64_t epoch,std::uint64_t now){
        if(running_||epoch!=epoch_||!observe(now))return false;
        // An uncorrelated late error could complete the next request;
        // abandon the whole connection on timeout.
        if(token_&&now>=deadline_)return fail(NativeCommandFailure::timeout());return true;
    }
    bool close(std::uint64_t epoch){
        if(running_||epoch!=epoch_)return false;
        if(token_)finish(CommandResult<std::string>::failure(NativeCommandFailure::connection_closed()));
        state_=State::closed;input_.clear();return true;
    }
    std::optional<Completion> take(){
        if(running_)return {};auto out=std::move(completion_);completion_.reset();return out;
    }
};
}
