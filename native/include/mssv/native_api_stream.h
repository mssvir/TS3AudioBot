// TS3AudioBot contributors. Licensed under OSL-3.0.
#pragma once
#include "mssv/native_call_models.h"
#include "mssv/native_api_auth.h"
#include <algorithm>
#include <array>
#include <cstddef>
#include <functional>
#include <span>
#include <string>
namespace mssv {
// Native API call metadata is constructed from a trusted authenticated
// principal. It deliberately does not retain the plaintext authorization token.
struct NativeApiCall:NativeInvokerData {
    std::optional<std::string> ip_address,request_url,body;
    static NativeApiCall anonymous(){
        NativeApiCall c;c.client_uid=ts::catalog::Uid{"anonymous"};return c;
    }
    static std::optional<NativeApiCall> from_principal(const ts::ApiPrincipal& principal,
        std::optional<std::string> ip={},std::optional<std::string> url={},std::optional<std::string> request_body={}){
        if(principal.status==ts::ApiAuthStatus::denied||
            (ip&&ip->size()>128)||(url&&url->size()>16384)||(request_body&&request_body->size()>2*1024*1024))return {};
        auto result=anonymous();
        if(principal.status==ts::ApiAuthStatus::authenticated){
            if(principal.uid_size>principal.uid.size()||!ts::api_auth_detail::valid_credential(principal.user(),128))return {};
            result.client_uid=ts::catalog::Uid{std::string(principal.user())};
        }else if(principal.status!=ts::ApiAuthStatus::anonymous)return {};
        result.ip_address=std::move(ip);result.request_url=std::move(url);result.body=std::move(request_body);return result;
    }
};
enum class NativeDataStreamStatus{pending,complete,failed};
struct NativeDataStreamChunk{std::size_t size=0;bool eof=false;};
// Owner-driven response stream. Producer emits at most one bounded chunk
// per step; sink may consume a prefix or report backpressure (zero).
// The owner waits for readiness before calling again. No worker/thread,
// sleep, hidden queue, or retry of already consumed bytes.
class NativeDataStream {
public:
    using Producer=std::function<std::optional<NativeDataStreamChunk>(std::span<std::byte>)>;
    using Sink=std::function<std::optional<std::size_t>(std::span<const std::byte>)>;
    explicit NativeDataStream(Producer producer):producer_(std::move(producer)){}
    NativeDataStream(const NativeDataStream&)=delete;
    NativeDataStream& operator=(const NativeDataStream&)=delete;
    void cancel()noexcept{status_=NativeDataStreamStatus::failed;}
    [[nodiscard]] NativeDataStreamStatus status()const noexcept{return status_;}
    [[nodiscard]] std::optional<std::string_view> text()const noexcept{return {};}
    [[nodiscard]] NativeDataStreamStatus step(const Sink& sink){
        if(status_!=NativeDataStreamStatus::pending)return status_;
        if(!sink||!producer_||running_){cancel();return status_;}
        running_=true;
        struct Guard{bool& flag;~Guard(){flag=false;}} guard{running_};
        try{
            if(offset_==size_&&!eof_){
                auto next=producer_(buffer_);
                if(status_!=NativeDataStreamStatus::pending)return status_;
                if(!next||next->size>buffer_.size()){cancel();return status_;}
                offset_=0;size_=next->size;eof_=next->eof;
            }
            if(offset_<size_){
                auto remaining=std::span<const std::byte>(buffer_).subspan(offset_,size_-offset_);
                auto consumed=sink(remaining);
                if(status_!=NativeDataStreamStatus::pending)return status_;
                if(!consumed||*consumed>remaining.size()){cancel();return status_;}
                offset_+=*consumed;
            }
            if(offset_==size_&&eof_)status_=NativeDataStreamStatus::complete;
        }catch(...){cancel();}
        return status_;
    }
private:
    Producer producer_;
    std::array<std::byte,16384> buffer_{};
    std::size_t offset_=0,size_=0;
    bool eof_=false,running_=false;
    NativeDataStreamStatus status_=NativeDataStreamStatus::pending;
};
} // namespace mssv
