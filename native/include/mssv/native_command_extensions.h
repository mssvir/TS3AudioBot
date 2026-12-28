// TS3AudioBot contributors. Licensed under OSL-3.0.
#pragma once
#include "mssv/native_command_dispatcher.h"
#include "mssv/native_dependency.h"
#include "mssv/native_json.h"
#include <array>
#include <charconv>
#include <memory>
#include <optional>
#include <stdexcept>
namespace mssv {
[[nodiscard]] inline CommandFilter native_get_command_filter(const NativeInjector& injector){
    auto value=injector.get<CommandFilter>();return value?*value:CommandFilter::ic3;
}
// Owner-local lazy selection, matching the managed non-thread-safe lazy.
class NativeLazyCommandFilter {
    std::shared_ptr<const NativeInjector> injector_;
    std::optional<CommandFilter> value_;
public:
    explicit NativeLazyCommandFilter(std::shared_ptr<const NativeInjector> injector):injector_(std::move(injector)){
        if(!injector_)throw std::invalid_argument("missing injector");
    }
    [[nodiscard]] CommandFilter get(){
        if(!value_)value_=native_get_command_filter(*injector_);
        return *value_;
    }
};
[[nodiscard]] inline NativeCommandResult native_command_to_string(NativeCommandResult result){
    if(!result.ok())return result;
    if(auto text=result.text())return {std::u16string(*text),{}};
    if(auto boolean=std::get_if<bool>(&result.value))return {std::u16string(*boolean?u"True":u"False"),{}};
    std::array<char,128> buffer{};
    std::to_chars_result converted;
    if(auto n=std::get_if<std::int64_t>(&result.value))converted=std::to_chars(buffer.data(),buffer.data()+buffer.size(),*n);
    else if(auto d=std::get_if<double>(&result.value))converted=std::to_chars(buffer.data(),buffer.data()+buffer.size(),*d);
    else return NativeCommandResult::failure(NativeCommandError::no_return_match);
    if(converted.ec!=std::errc{})return NativeCommandResult::failure(NativeCommandError::no_return_match);
    auto text=native_utf8_to_utf16(std::string_view(buffer.data(),static_cast<std::size_t>(converted.ptr-buffer.data())));
    if(!text)return NativeCommandResult::failure(NativeCommandError::no_return_match);
    return {std::move(*text),{}};
}
[[nodiscard]] inline NativeCommandResult native_execute_to_string(const NativeCommandDispatcher& dispatcher,
    std::u16string_view request,NativeCommandContext& context){
    return native_command_to_string(dispatcher.execute(request,context));
}
} // namespace mssv
