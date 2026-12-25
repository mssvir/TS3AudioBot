// TS3AudioBot contributors. Licensed under OSL-3.0.
#pragma once
#include <istream>
#include <ostream>
#include <optional>
#include <string>
#include <string_view>
#include <functional>
namespace mssv {
// Explicit interactive CLI only; never called by the service reactor.
// EOF cancels instead of accepting an implicit default. Line input is
// used instead of platform-specific unbuffered console key handling.
inline std::optional<std::string> native_prompt_line(std::istream& in,std::size_t max=4096){
    std::string result;bool overflow=false;
    for(;;){
        auto c=in.get();
        if(c==std::char_traits<char>::eof())return result.empty()||overflow||in.bad()?std::nullopt:std::optional<std::string>(std::move(result));
        if(c=='\n')break;
        if(result.size()<max)result+=static_cast<char>(c);else overflow=true;
    }
    if(overflow)return {};
    if(result.ends_with('\r'))result.pop_back();return result;
}
inline std::optional<bool> native_user_agree(std::istream& in,bool default_to=true){
    for(;;){
        auto line=native_prompt_line(in);if(!line)return {};
        if(line->empty())return default_to;
        if(*line=="y"||*line=="Y")return true;
        if(*line=="n"||*line=="N")return false;
    }
}
template<class Action>
std::optional<std::string> native_loop_action(std::istream& in,std::ostream& out,
    std::string_view question,Action&& action){
    for(;;){
        out<<question<<'\n'<<std::flush;if(!out)return {};
        auto line=native_prompt_line(in);if(!line)return {};
        if(std::invoke(action,*line))return line;
    }
}
}
