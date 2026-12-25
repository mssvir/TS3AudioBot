// TS3AudioBot contributors. Licensed under OSL-3.0.
#pragma once
#include "mssv/native_command_parser.h"
namespace mssv {
struct NativeAstError {
    std::u16string request,description;
    std::size_t position=0,length=0;
    std::optional<std::u16string> format()const{
        if(request.size()>NativeCommandParser::max_input||
            description.size()>NativeCommandParser::max_input||
            position>request.size()||length>request.size()-position)return {};
        auto out=request;out+=u'\n';
        if(position==1)out+=u'.';else if(position>1)out.append(position,u' ');
        out.append(length,u'~');out+=u"^\nError: ";out+=description;out+=u'\n';return out;
    }
    static NativeAstError from_node(const CommandAst& ast,const CommandAstNode& node,std::u16string description){
        return {ast.request,std::move(description),node.position,node.length};
    }
};
}
