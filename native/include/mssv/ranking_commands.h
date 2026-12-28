// KBTS3AudioBot contributors. Licensed under OSL-3.0.
// Explicit trusted-message command registry; no implicit privilege bypass.
#pragma once
#include "mssv/ranking_interfaces.h"
namespace mssv::ranking {
class ICommandRegistry{
public:
    using Handler=std::function<bool(const NativeClientCall&,Completion<bool>)>;
    virtual ~ICommandRegistry()=default;
    virtual bool register_command(std::string_view,Handler)=0;
};
class RankingCommandManager:public ICommandRegistry,public ICommandHandler{
    std::map<std::string,Handler,std::less<>> commands_;
    using Authorization=std::function<bool(const NativeClientCall&,std::string_view)>;
    Authorization authorize_;
    bool sealed_=false;
    static std::string lower(std::string_view value){
        std::string result(value);for(char& c:result)if(c>='A'&&c<='Z')c=static_cast<char>(c+32);return result;
    }
public:
    explicit RankingCommandManager(Authorization authorize):authorize_(std::move(authorize)){}
    bool register_command(std::string_view command,Handler handler)override{
        if(sealed_||!handler||command.empty()||command.size()>128||commands_.size()>=1024)return false;
        for(unsigned char c:command)if(c<=32||c>=127)return false;
        return commands_.emplace(lower(command),std::move(handler)).second;
    }
    bool load_module(ICommandModule& module){
        if(sealed_)return false;
        auto before=commands_;
        try{if(module.register_commands(*this))return true;}catch(...){}
        commands_.swap(before);return false;
    }
    void seal()noexcept{sealed_=true;}
    // false: not admitted, no completion. For accepted operations the
    // handler must invoke its completion exactly once, on the owner.
    bool try_handle_command(const NativeClientCall& message,Completion<bool> completion)override{
        if(!sealed_||!authorize_||!completion||message.text_message.size()>16384)return false;
        auto text=native_utf16_to_utf8(message.text_message);if(!text)return false;
        std::string_view s=*text;while(s.starts_with(" "))s.remove_prefix(1);
        auto key=lower(s.substr(0,s.find(' ')));auto i=commands_.find(key);
        if(i==commands_.end()||!authorize_(message,key))return false;
        return i->second(message,std::move(completion));
    }
};
}
