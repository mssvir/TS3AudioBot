// Licensed under the Open Software License v. 3.0.
#ifndef MSSV_NATIVE_HTTP_READ_RESPONSE_H
#define MSSV_NATIVE_HTTP_READ_RESPONSE_H
#include "mssv/native_http_read_request.h"
#include "mssv/native_bot_read_api.h"

namespace mssv::ts {
enum class HttpWriteStatus { incomplete,ready,capacity,invalid };
struct HttpWriteResult {
    HttpWriteStatus status=HttpWriteStatus::invalid;
    unsigned http_status=0;
    std::size_t size=0,required=0;
};
namespace http_response_detail {
struct Reply {
    unsigned code;
    std::string_view status_line,body,extra_headers{};
};
inline constexpr Reply forbidden{403,"403 Forbidden",
    R"json({"ErrorCode":11,"ErrorName":"MissingRights","ErrorMessage":"Access denied"})json"};
inline constexpr Reply internal{500,"500 Internal Server Error",
    R"json({"ErrorCode":1,"ErrorName":"InternalError","ErrorMessage":"Request could not be completed"})json"};
inline constexpr Reply malformed{400,"400 Bad Request",
    R"json({"ErrorCode":16,"ErrorName":"NotSupported","ErrorMessage":"Invalid request"})json"};
inline constexpr Reply too_large{431,"431 Request Header Fields Too Large",
    R"json({"ErrorCode":16,"ErrorName":"NotSupported","ErrorMessage":"Request headers too large"})json"};
inline Reply api_reply(BotReadApiStatus status) noexcept
{
    using S=BotReadApiStatus;
    switch(status){
    case S::unauthorized:return {401,"401 Unauthorized",
        R"json({"ErrorCode":2,"ErrorName":"Unauthorized","ErrorMessage":"Authentication failed"})json",
        "WWW-Authenticate: Basic realm=\"TS3AudioBot\"\r\n"};
    case S::forbidden:
    case S::not_found:return forbidden; // do not disclose target existence
    case S::malformed:return malformed;
    case S::unsupported:return {404,"404 Not Found",
        R"json({"ErrorCode":15,"ErrorName":"FunctionNotFound","ErrorMessage":"Unknown command"})json"};
    case S::method_not_allowed:return {405,"405 Method Not Allowed",
        R"json({"ErrorCode":16,"ErrorName":"NotSupported","ErrorMessage":"Method not allowed"})json",
        "Allow: GET\r\n"};
    case S::unavailable:return {503,"503 Service Unavailable",
        R"json({"ErrorCode":1,"ErrorName":"InternalError","ErrorMessage":"Service temporarily unavailable"})json"};
    default:return internal;
    }
}
}
// Offline response framing for a single parsed request. Body is the exact
// prefix produced by the trusted read dispatcher, never raw request data.
// On errors use only fixed redacted JSON, not upstream messages, paths,
// credentials or partial success bodies. Caller supplies stable disjoint
// body/output buffers. No bytes are emitted until the total size fits.
// No CORS grant, cookies, compression, keepalive or network operation.
// Deliberate security divergence: missing and forbidden bot targets are
// indistinguishable externally; actual legacy error parity remains open.
[[nodiscard]] inline HttpWriteResult write_native_http_read_response(
    const HttpReadRequest& request,const BotReadApiResult& result,
    std::string_view body,std::span<char> output) noexcept
{
    using S=HttpWriteStatus;
    using H=HttpReadStatus;
    using A=BotReadApiStatus;
    using namespace http_response_detail;
    Reply reply=internal;
    switch(request.status){
    case H::incomplete:return {S::incomplete};
    case H::malformed:reply=malformed;break;
    case H::too_large:reply=too_large;break;
    case H::ready:
        if(result.status==A::ready){
            if(body.empty()||body.size()>2*1024*1024||
                result.size!=body.size()||result.required!=result.size)
                return {};
            reply={200,"200 OK",body};
        }else reply=api_reply(result.status);
        break;
    default:return {};
    }
    const auto emit=[&](auto& writer){
        writer.append("HTTP/1.1 ");writer.append(reply.status_line);
        writer.append("\r\nContent-Type: application/json\r\nContent-Length: ");
        writer.number(reply.body.size());
        writer.append("\r\nCache-Control: no-cache, no-store, must-revalidate\r\n"
            "X-Content-Type-Options: nosniff\r\nConnection: close\r\n");
        writer.append(reply.extra_headers);writer.append("\r\n");
        // HEAD never transmits a body, even for an unsupported method.
        if(request.status!=H::ready||request.method!="HEAD")writer.append(reply.body);
    };
    bot_json_detail::Writer measure;emit(measure);
    const auto required=measure.size();
    if(output.size()<required)return {S::capacity,reply.code,0,required};
    bot_json_detail::Writer writer(output.data());emit(writer);
    return {S::ready,reply.code,writer.size(),required};
}
} // namespace mssv::ts
#endif
