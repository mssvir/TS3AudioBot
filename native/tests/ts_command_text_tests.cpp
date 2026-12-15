// Licensed under the Open Software License v. 3.0.
#include "mssv/ts_command_text.h"
#include <array>
#include <iostream>
#include <stdexcept>
namespace {
using namespace mssv::ts;
void expect(bool v,const char* m){if(!v)throw std::runtime_error(m);}
void exercise()
{
    std::array<char,256> out{},decoded{};
    const std::string_view value="a\\b/c d|e\f\n\r\t\v";
    const std::string_view escaped=R"(a\\b\/c\sd\pe\f\n\r\t\v)";
    const auto n=escape_command_value(value,out);
    expect(n&&std::string_view(out.data(),*n)==escaped,"managed escaping table");
    const auto m=unescape_command_value(escaped,decoded);
    expect(m&&std::string_view(decoded.data(),*m)==value,"roundtrip");
    const std::string_view utf8="\xd8\xb3\xd9\x84\xd8\xa7\xd9\x85";
    expect(escape_command_value(utf8,out)==utf8.size()&&
        std::string_view(out.data(),utf8.size())==utf8,"UTF-8 byte preservation");
    out.fill('x');const auto canary=out;
    expect(!escape_command_value(value,std::span{out}.first(1))&&out==canary,"short output");
    expect(!escape_command_value(std::string_view("a\0b",3),out)&&out==canary,"NUL rejected");
    expect(!escape_command_value("\x01",out)&&out==canary,"control rejected");
    expect(!unescape_command_value(R"(x\q)",out)&&out==canary,"unknown escape");
    expect(!unescape_command_value("x\\",out)&&out==canary,"trailing slash");
    expect(!unescape_command_value("x\n",out)&&out==canary,"raw newline rejected");
    const std::array<CommandField,4> fields{{{"alpha","AQIDBA=="},{"omega","A/B+C="},{"ot","1"},{"ip",""}}};
    const auto size=build_command_text("clientinitiv",fields,out);
    expect(size&&std::string_view(out.data(),*size)==R"(clientinitiv alpha=AQIDBA== omega=A\/B+C= ot=1 ip=)",
        "clientinitiv managed form");
    const std::array<CommandField,2> injected{{{"msg","a b|c\n"},{"targetmode","1"}}};
    const auto safe=build_command_text("sendtextmessage",injected,out);
    expect(safe&&std::string_view(out.data(),*safe)==R"(sendtextmessage msg=a\sb\pc\n targetmode=1)",
        "escape separators");
    out.fill('x');
    const std::array<CommandField,1> bad_key{{{"a=b","x"}}};
    const std::array<CommandField,2> duplicate{{{"msg","a"},{"msg","b"}}};
    expect(!build_command_text("bad command",fields,out)&&out==canary,"invalid name");
    expect(!build_command_text("cmd",bad_key,out)&&out==canary,"invalid key");
    expect(!build_command_text("cmd",duplicate,out)&&out==canary,"duplicate key");
    expect(!build_command_text("clientinitiv",fields,std::span{out}.first(4))&&out==canary,
        "atomic short command");
    std::array<CommandField,command_field_limit+1> many{};
    expect(!build_command_text("cmd",many,out),"too many fields");
    expect(build_command_text("whoami",{},out)==6,"empty parameter list");
}
}
int main(){try{exercise();std::cout<<"mssv command text tests: ok\n";return 0;}
catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
