// TS3AudioBot contributors. Licensed under OSL-3.0.
// Authenticated command API adapter. Listener admission and HTTP framing
// are independent; caller must use a trusted encrypted or local transport.
#pragma once
#include "mssv/native_api_stream.h"
#include "mssv/native_api_json.h"
namespace mssv {
struct NativeWebApiResponse {int status=500;std::string body;};
namespace native_web_api_detail {
inline std::optional<std::u16string> unescape(std::u16string_view input){
    auto raw=native_utf16_to_utf8(input);if(!raw)return {};
    std::string decoded;decoded.reserve(raw->size());
    for(std::size_t i=0;i<raw->size();++i){
        auto c=(*raw)[i];if(c=='%'){
            if(i+2>=raw->size())return {};
            auto a=native_json_detail::hex((*raw)[i+1]),b=native_json_detail::hex((*raw)[i+2]);
            if(a<0||b<0)return {};
            c=static_cast<char>((a<<4)|b);
            i+=2;
        }
        if(!c)return {};
        decoded+=c;
    }
    return native_utf8_to_utf16(decoded);
}
inline bool decode_ast(CommandAst& ast,CommandAstNode& n){
    if(n.kind==CommandAstKind::command){for(auto& child:n.parameters)if(!decode_ast(ast,child))return false;return true;}
    auto decoded=unescape(ast.value(n));if(!decoded)return false;
    n.kind=CommandAstKind::quoted_string;n.quoted_value=std::move(*decoded);return true;
}
inline int status(NativeCommandError e)noexcept{
    switch(e){
    case NativeCommandError::unauthorized:return 401;
    case NativeCommandError::missing_rights:return 403;
    case NativeCommandError::function_not_found:return 404;
    case NativeCommandError::ambiguous_call:case NativeCommandError::missing_parameter:case NativeCommandError::not_supported:return 400;
    case NativeCommandError::missing_context:case NativeCommandError::command_error:case NativeCommandError::no_return_match:return 422;
    default:return 500;
    }
}
inline NativeWebApiResponse error(NativeCommandError e){
    auto value=NativeApiResult::error(e,std::string(native_command_error_name(e))).serialize();
    return {status(e),value.value_or("{}")};
}
}
class NativeWebApi {
    const NativeCommandDispatcher& dispatcher_;
public:
    using Rights=std::function<bool(const NativeApiCall&,std::u16string_view)>;
    explicit NativeWebApi(const NativeCommandDispatcher& d):dispatcher_(d){}
    NativeWebApiResponse execute(std::string_view target,std::optional<std::string_view> authorization,
        bool trusted_transport,bool anonymous,ts::ActiveApiTokenLookup lookup,void* lookup_context,
        std::string_view remote,std::string_view body,std::string_view content_type,
        std::size_t budget,CommandFilter filter,const Rights& rights)const{
        using namespace native_web_api_detail;
        if(!trusted_transport||!rights)return error(NativeCommandError::unauthorized);
        auto principal=ts::authenticate_native_api(authorization,anonymous,lookup,lookup_context);
        if(principal.status==ts::ApiAuthStatus::denied)return error(NativeCommandError::unauthorized);
        if(body.size()>2*1024*1024)return {413,"{}"};
        if(!target.starts_with("/api/")||target.size()>16384||target.find('\0')!=target.npos||remote.empty()||!budget||budget>4096)
            return error(NativeCommandError::missing_parameter);
        auto data=NativeApiCall::from_principal(principal,std::string(remote),std::string(target),
            content_type=="application/json"?std::optional<std::string>(body):std::nullopt);
        if(!data)return error(NativeCommandError::command_error);
        auto uri=native_utf8_to_utf16(target.substr(4));if(!uri)return error(NativeCommandError::command_error);
        auto ast=NativeCommandParser::parse(*uri,u'/',u'/');
        if(!ast||ast->root.kind!=CommandAstKind::command||!decode_ast(*ast,ast->root))return error(NativeCommandError::command_error);
        NativeCommandContext context;
        context.filter=filter;context.remaining_complexity=budget;
        context.origin=NativeCommandContext::Origin::api;context.invoker_uid=data->client_uid.value;
        context.authorize=[&](auto right){return rights(*data,right);};
        auto result=dispatcher_.execute_ast(*ast,context);
        if(!result.ok())return error(*result.error);
        if(std::holds_alternative<std::monostate>(result.value))return {204,{}};
        NativeJson value;
        if(auto structured=std::get_if<NativeStructuredResult>(&result.value))value=std::move(structured->raw);
        else if(auto text=result.text()){auto utf=native_utf16_to_utf8(*text);if(!utf)return error(NativeCommandError::internal_error);value.value=std::move(*utf);}
        else if(auto p=std::get_if<bool>(&result.value))value.value=*p;
        else if(auto p=std::get_if<std::int64_t>(&result.value))value.value=*p;
        else if(auto p=std::get_if<double>(&result.value))value.value=*p;
        else return error(NativeCommandError::no_return_match);
        auto json=NativeApiResult{std::move(value),{},false}.serialize();
        return json?NativeWebApiResponse{200,std::move(*json)}:error(NativeCommandError::internal_error);
    }
};
}
