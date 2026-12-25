// TS3AudioBot contributors. Licensed under OSL-3.0.
#pragma once
#include "mssv/native_json.h"
#include <string>
#include <string_view>
namespace mssv {
enum class SelfDiagnoseLevel { info,warning,error };
inline std::string_view self_diagnose_level_name(SelfDiagnoseLevel level) noexcept {
    switch(level){
        case SelfDiagnoseLevel::info:return "Info";
        case SelfDiagnoseLevel::warning:return "Warning";
        case SelfDiagnoseLevel::error:return "Error";
    }
    return {};
}
struct SelfDiagnoseMessage {
    std::string description,category;
    SelfDiagnoseLevel level_value;
    [[nodiscard]] std::string_view level()const noexcept{return self_diagnose_level_name(level_value);}
    [[nodiscard]] NativeJson json()const{
        return NativeJson{NativeJson::Object{{"Description",NativeJson{description}},
            {"Category",NativeJson{category}},{"Level",NativeJson{std::string(level())}}}};
    }
};
}
