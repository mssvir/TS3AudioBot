// TS3AudioBot contributors. Licensed under OSL-3.0.
// OpenAPI 3 command documentation from admitted native metadata.
#pragma once
#include "mssv/native_command_binding.h"
#include <span>
namespace mssv {
struct NativeOpenApiType {
    enum class Kind {none,boolean,i8,u8,i16,u16,i32,u32,i64,u64,f32,f64,duration,date,text,object,command,array};
    Kind kind=Kind::none;
    // Number of outer array wrappers, rather than recursive owning pointers.
    unsigned arrays=0;
};
struct NativeOpenApiParameter {
    enum class Kind {injected,normal,command,array,tail};
    std::string name;Kind kind=Kind::normal;NativeOpenApiType type;std::string description;
};
struct NativeOpenApiCommand {
    NativeCommandMetadata metadata;
    std::vector<NativeOpenApiParameter> parameters;
    NativeOpenApiType returns;
    bool root_is_group=false;
};
struct NativeOpenApiBot {std::uint64_t id;std::string name;};
namespace native_openapi_detail {
using J=NativeJson;using O=J::Object;using A=J::Array;
inline J text(std::string_view s){return J{std::string(s)};}
inline bool segment(std::string_view s)noexcept{
    if(s.empty()||s.size()>128)return false;
    for(char c:s)if(!((c>='a'&&c<='z')||(c>='A'&&c<='Z')||(c>='0'&&c<='9')||c=='_'||c=='-'))return false;
    return true;
}
inline std::optional<J> schema(NativeOpenApiType t){
    using K=NativeOpenApiType::Kind;
    std::string_view type,format;
    switch(t.kind){
    case K::none:return {};
    case K::boolean:type="boolean";break;
    case K::i8:type="integer";format="int8";break;
    case K::u8:type="integer";format="uint8";break;
    case K::i16:type="integer";format="int16";break;
    case K::u16:type="integer";format="uint16";break;
    case K::i32:type="integer";format="int32";break;
    case K::u32:type="integer";format="uint32";break;
    case K::i64:type="integer";format="int64";break;
    case K::u64:type="integer";format="uint64";break;
    case K::f32:type="number";format="float";break;
    case K::f64:type="number";format="double";break;
    case K::duration:type="string";format="duration";break;
    case K::date:type="string";format="date-time";break;
    case K::text:type="string";break;
    case K::object:type="object";break;
    case K::command:type="string";format="ts3-command";break;
    case K::array:type="array";break;
    default:return {};
    }
    if(t.arrays>8)return {};
    O base{{"type",text(type)}};if(!format.empty())base.emplace("format",text(format));
    if(t.kind==K::array)base.emplace("items",J{O{}});
    J result{std::move(base)};
    for(unsigned i=0;i<t.arrays;++i)result=J{O{{"type",text("array")},{"items",std::move(result)}}};
    return result;
}
}
inline std::optional<NativeJson> native_generate_openapi(std::span<const NativeOpenApiCommand> commands,
    std::span<const NativeOpenApiBot> bots){
    using namespace native_openapi_detail;
    if(commands.size()>4096||bots.size()>4096)return {};
    O paths;A servers{J{O{{"url",text("/api")},{"description",text("Your Ts3AudioBot server.")}}}};
    for(auto& bot:bots){
        if(bot.name.size()>256||!native_utf8_to_utf16(bot.name))return {};
        servers.push_back(J{O{{"url",text("/api/bot/use/"+std::to_string(bot.id)+"/(/")},{"description",text("Bot "+bot.name)}}});
    }
    for(auto& cmd:commands){
        auto name=native_utf16_to_utf8(cmd.metadata.path);if(!name||name->size()>256||cmd.parameters.size()>128)return {};
        std::string path;std::string_view rest=*name;std::string first;
        while(!rest.empty()){
            auto n=rest.find(' ');auto part=rest.substr(0,n);if(!segment(part))return {};
            if(first.empty())first=part;path+='/';path+=part;
            if(n==rest.npos)break;rest.remove_prefix(n+1);if(rest.empty())return {};
        }
        if(path.empty())return {};
        A parameters;std::set<std::string,std::less<>> seen;
        for(auto& p:cmd.parameters){
            if(p.kind==NativeOpenApiParameter::Kind::injected)continue;
            if(!segment(p.name)||!seen.insert(p.name).second||p.description.size()>65536)return {};
            path+="/{"+p.name+"}";
            if(p.kind==NativeOpenApiParameter::Kind::array)path+="...";
            auto shape=schema(p.type);if(!shape)return {};
            O parameter{{"name",text(p.name)},{"in",text("path")},{"required",J{true}},
                {"description",text(p.description)},{"schema",std::move(*shape)}};
            parameters.push_back(J{std::move(parameter)});
        }
        if(paths.contains(path))continue; // first overload wins as in the managed generator
        A tags;if(cmd.root_is_group)tags.push_back(text(first));
        std::string description;
        if(cmd.metadata.override_help){auto d=native_utf16_to_utf8(*cmd.metadata.override_help);if(!d)return {};description=std::move(*d);}
        else if(!cmd.metadata.usages.empty()){auto d=native_utf16_to_utf8(cmd.metadata.usages.front().help);if(!d)return {};description=std::move(*d);}
        O response;
        if(cmd.returns.kind==NativeOpenApiType::Kind::none)
            response.emplace("204",J{O{{"description",text("Successful")}}});
        else{
            auto shape=schema(cmd.returns);if(!shape)return {};
            response.emplace("200",J{O{{"description",text("Successful")},
                {"content",J{O{{"application/json",J{O{{"schema",std::move(*shape)}}}}}}}}});
        }
        O op{{"tags",J{std::move(tags)}},{"description",text(description)},
            {"parameters",J{std::move(parameters)}},{"responses",J{std::move(response)}}};
        paths.emplace(std::move(path),J{O{{"get",J{std::move(op)}}}});
    }
    O info{{"version",text("1.0.0")},{"title",text("Ts3AudioBot API")},{"description",text("The Ts3AudioBot api interface.")}};
    O schemes{{"default_basic",J{O{{"type",text("http")},{"scheme",text("basic")}}}}};
    return J{O{{"openapi",text("3.0.0")},{"info",J{std::move(info)}},{"paths",J{std::move(paths)}},
        {"servers",J{std::move(servers)}},{"components",J{O{{"securitySchemes",J{std::move(schemes)}}}}},
        {"security",J{A{J{O{{"default_basic",J{A{}}}}}}}}}};
}
} // namespace mssv
