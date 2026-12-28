// KBTS3AudioBot contributors. Licensed under OSL-3.0.
// Chat completions wire adapter. Credential admission, TLS, fixed-origin
// POST and cancellation belong to the existing shared HTTP worker.
#pragma once
#include "mssv/native_json.h"
namespace mssv {
struct PluginChatRequest {std::string url,content_type,body;};
inline std::optional<PluginChatRequest> plugin_chat_request(std::string_view prompt,
    std::string_view model="gpt-4") {
    if(prompt.empty()||prompt.size()>16384||model.empty()||model.size()>128||
       !native_utf8_to_utf16(prompt))return {};
    for(char c:model)if(!((c>='a'&&c<='z')||(c>='A'&&c<='Z')||
        (c>='0'&&c<='9')||c=='-'||c=='_'||c=='.'))return {};
    NativeJson::Array messages{
        NativeJson{NativeJson::Object{{"role",NativeJson{std::string("system")}},
            {"content",NativeJson{std::string("You are a helpful assistant.")}}}},
        NativeJson{NativeJson::Object{{"role",NativeJson{std::string("user")}},
            {"content",NativeJson{std::string(prompt)}}}}};
    auto body=NativeJsonWriter::serialize(NativeJson{NativeJson::Object{
        {"messages",NativeJson{std::move(messages)}},{"model",NativeJson{std::string(model)}}}});
    if(!body)return {};
    return PluginChatRequest{"https://api.openai.com/v1/chat/completions","application/json",std::move(*body)};
}
inline std::optional<std::string> plugin_chat_response(unsigned status,std::string_view bytes) {
    if(status<200||status>=300||bytes.size()>256*1024)return {};
    auto root=NativeJsonParser::parse(bytes);
    if(!root)return {};
    auto choices=root->member("choices");
    if(!choices)return {};
    auto array=std::get_if<NativeJson::Array>(&choices->value);
    if(!array||array->empty())return {};
    auto message=array->front().member("message");
    if(!message)return {};
    auto content=message->member("content");
    if(!content)return {};
    auto answer=std::get_if<std::string>(&content->value);
    if(!answer||answer->empty()||answer->size()>8192||
       answer->find('\0')!=answer->npos)return {};
    // Display untrusted model text without allowing it to inject BBCode tags.
    // Unicode fullwidth brackets preserve readability but intentionally differ
    // from the managed unescaped rendering.
    std::string safe;
    for(char c:*answer) {
        if(c=='[')safe+="［";
        else if(c==']')safe+="］";
        else safe+=c;
        if(safe.size()>8192)return {};
    }
    return "[b][color=#24336b]"+safe+"[/color][/b]";
}
} // namespace mssv
