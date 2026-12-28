// KBTS3AudioBot contributors. Licensed under OSL-3.0.
// WatchParty wire format only: no HTTP calls or automatic command registration.
#pragma once
#include "mssv/native_json.h"
namespace mssv {
struct WatchPartyRequest {
    std::string url,content_type,body;
};
inline std::optional<WatchPartyRequest> watch_party_request(std::string_view video) {
    if(video.size()>4096||!native_utf8_to_utf16(video))return {};
    auto body=NativeJsonWriter::serialize(NativeJson{NativeJson::Object{
        {"video",NativeJson{std::string(video)}}}});
    if(!body)return {};
    return WatchPartyRequest{"https://w.karich.design/createRoom","application/json",std::move(*body)};
}
inline std::optional<std::string> watch_party_response(unsigned status,
    std::string_view response,std::string_view video) {
    if(status<200||status>=300||response.size()>64*1024||video.size()>4096||
       !native_utf8_to_utf16(video))return {};
    auto root=NativeJsonParser::parse(response);
    if(!root)return {};
    auto field=root->member("name");
    if(!field)return {};
    auto name=std::get_if<std::string>(&field->value);
    if(!name||name->empty()||name->size()>128||*name=="error")return {};
    // The historical endpoint concatenates "/watch" and name. Admit
    // only one safe path segment, optionally prefixed by a slash.
    std::string_view segment=*name;
    if(segment.starts_with('/'))segment.remove_prefix(1);
    if(segment.empty())return {};
    for(char c:segment)if(!((c>='a'&&c<='z')||(c>='A'&&c<='Z')||
        (c>='0'&&c<='9')||c=='-'||c=='_'))return {};
    return "[b][color=red]Created a new WatchParty room[/color][/b] with video "+
        std::string(video)+"!\nhttps://w.karich.design/watch"+*name;
}
} // namespace mssv
