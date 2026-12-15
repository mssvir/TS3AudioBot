// Licensed under the Open Software License v. 3.0.
#ifndef MSSV_TS_COMMAND_TEXT_H
#define MSSV_TS_COMMAND_TEXT_H
#include <algorithm>
#include <cstddef>
#include <optional>
#include <span>
#include <string_view>

namespace mssv::ts {
inline constexpr std::size_t command_text_limit=65536;
inline constexpr std::size_t command_field_limit=64;
struct CommandField {std::string_view key,value;};
// Strict UTF-8 scalar-value validation, independent of the command grammar.
// Reject overlong forms, surrogate encodings, truncated sequences and
// values beyond U+10FFFF. ASCII controls are handled by the grammar.
[[nodiscard]] inline bool valid_command_utf8(std::string_view text) noexcept
{
    if(text.size()>command_text_limit)return false;
    std::size_t i=0;
    while(i<text.size()){
        const auto first=static_cast<unsigned char>(text[i++]);
        if(first<=0x7f)continue;
        std::size_t remaining=0;
        unsigned char lo=0x80,hi=0xbf;
        if(first>=0xc2&&first<=0xdf)remaining=1;
        else if(first>=0xe0&&first<=0xef){
            remaining=2;
            if(first==0xe0)lo=0xa0;
            if(first==0xed)hi=0x9f;
        }else if(first>=0xf0&&first<=0xf4){
            remaining=3;
            if(first==0xf0)lo=0x90;
            if(first==0xf4)hi=0x8f;
        }else return false;
        if(remaining>text.size()-i)return false;
        const auto second=static_cast<unsigned char>(text[i++]);
        if(second<lo||second>hi)return false;
        for(std::size_t j=1;j<remaining;++j){
            const auto next=static_cast<unsigned char>(text[i++]);
            if(next<0x80||next>0xbf)return false;
        }
    }
    return true;
}
namespace command_detail {
constexpr char escape_code(char ch) noexcept
{
    switch(ch){
    case '\\':return '\\';case '/':return '/';case ' ':return 's';
    case '|':return 'p';case '\f':return 'f';case '\n':return 'n';
    case '\r':return 'r';case '\t':return 't';case '\v':return 'v';
    default:return 0;
    }
}
constexpr char decode_code(char ch) noexcept
{
    switch(ch){
    case '\\':return '\\';case '/':return '/';case 's':return ' ';
    case 'p':return '|';case 'f':return '\f';case 'n':return '\n';
    case 'r':return '\r';case 't':return '\t';case 'v':return '\v';
    default:return 0;
    }
}
constexpr bool raw_byte_allowed(char ch) noexcept
{
    const auto b=static_cast<unsigned char>(ch);
    return b>=32&&b!=127;
}
inline bool name(std::string_view text) noexcept
{
    if(text.empty()||text.size()>64)return false;
    return std::all_of(text.begin(),text.end(),[](char c){
        return (c>='a'&&c<='z')||(c>='0'&&c<='9')||c=='_';
    });
}
inline std::optional<std::size_t> escaped_size(std::string_view text) noexcept
{
    if(!valid_command_utf8(text))return std::nullopt;
    std::size_t total=0;
    for(char c:text){
        const auto escape=escape_code(c);
        if(!escape&&!raw_byte_allowed(c))return std::nullopt;
        total+=escape?2:1;
        if(total>command_text_limit)return std::nullopt;
    }
    return total;
}
inline std::size_t write_escaped(std::string_view text,std::span<char> out) noexcept
{
    std::size_t cursor=0;
    for(char c:text){
        const auto escape=escape_code(c);
        if(escape){out[cursor++]='\\';out[cursor++]=escape;}
        else out[cursor++]=c;
    }
    return cursor;
}
}
// TeamSpeak byte-oriented escaping matching TsString for valid UTF-8.
// Reject malformed UTF-8, NUL and non-protocol control
// bytes rather than silently encoding ambiguous command separators.
// Disjoint buffers only. No NUL terminator; output untouched on rejection.
[[nodiscard]] inline std::optional<std::size_t> escape_command_value(
    std::string_view text,std::span<char> out) noexcept
{
    const auto size=command_detail::escaped_size(text);
    if(!size||out.size()<*size)return std::nullopt;
    return command_detail::write_escaped(text,out);
}
[[nodiscard]] inline std::optional<std::size_t> unescape_command_value(
    std::string_view text,std::span<char> out) noexcept
{
    if(!valid_command_utf8(text))return std::nullopt;
    std::size_t size=0;
    for(std::size_t i=0;i<text.size();++i){
        if(text[i]=='\\'){
            if(++i==text.size()||!command_detail::decode_code(text[i]))return std::nullopt;
        }else if(!command_detail::raw_byte_allowed(text[i]))return std::nullopt;
        ++size;
    }
    if(out.size()<size)return std::nullopt;
    std::size_t cursor=0;
    for(std::size_t i=0;i<text.size();++i){
        const char c=text[i];
        out[cursor++]=c=='\\'?command_detail::decode_code(text[++i]):c;
    }
    return size;
}
// Single-row commands with named parameters, no raw command interpolation.
// Strict lowercase ASCII names; reject duplicate keys, bound count and
// size, preserve caller's parameter order. Multi-row/options are not
// implemented. No allocation, no partial write, disjoint inputs/output.
[[nodiscard]] inline std::optional<std::size_t> build_command_text(
    std::string_view command,std::span<const CommandField> fields,std::span<char> out) noexcept
{
    if(!command_detail::name(command)||fields.size()>command_field_limit)return std::nullopt;
    std::size_t total=command.size();
    for(std::size_t i=0;i<fields.size();++i){
        const auto& field=fields[i];
        if(!command_detail::name(field.key))return std::nullopt;
        for(std::size_t j=0;j<i;++j)if(fields[j].key==field.key)return std::nullopt;
        const auto size=command_detail::escaped_size(field.value);
        if(!size)return std::nullopt;
        const auto added=2+field.key.size()+*size;
        if(added>command_text_limit-total)return std::nullopt;
        total+=added;
    }
    if(out.size()<total)return std::nullopt;
    std::copy(command.begin(),command.end(),out.begin());
    std::size_t cursor=command.size();
    for(const auto& field:fields){
        out[cursor++]=' ';
        std::copy(field.key.begin(),field.key.end(),out.begin()+cursor);
        cursor+=field.key.size();out[cursor++]='=';
        cursor+=command_detail::write_escaped(field.value,out.subspan(cursor));
    }
    return cursor;
}
} // namespace mssv::ts
#endif
