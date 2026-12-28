// TS3AudioBot contributors. Licensed under OSL-3.0.
#pragma once
#include "mssv/native_json.h"
#include "mssv/native_result.h"
namespace mssv {
class NativeJsonSerializable {
public:
    virtual ~NativeJsonSerializable()=default;
    virtual bool expects_string()const noexcept=0;
    virtual NativeJson to_json()const=0;
    virtual NativeErrorResult<std::string> from_json(const NativeJson&)=0;
};
inline NativeErrorResult<std::string> native_config_from_json(NativeJsonSerializable& target,
    std::string_view input,NativeJsonLimits limits={}){
    using R=NativeErrorResult<std::string>;
    if(input.size()>limits.bytes)return R::failure("JSON input exceeds limit");
    if(target.expects_string()){
        if(input.size()>limits.string_bytes||!native_utf8_to_utf16(input))return R::failure("Invalid JSON string input");
        return target.from_json(NativeJson{std::string(input)});
    }
    auto parsed=NativeJsonParser::parse(input,limits);
    return parsed?target.from_json(*parsed):R::failure("Invalid JSON input");
}
inline std::optional<std::string> native_config_to_json(const NativeJsonSerializable* value,NativeJsonLimits limits={}){
    // Compact deterministic serialization; formatting is independent
    // of configuration semantics. Null interface is JSON null.
    return NativeJsonWriter::serialize(value?value->to_json():NativeJson{},limits);
}
}
