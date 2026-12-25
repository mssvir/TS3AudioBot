// Licensed under the Open Software License v. 3.0.
#ifndef MSSV_TS_COMMAND_TEXT_H
#define MSSV_TS_COMMAND_TEXT_H
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>

namespace mssv::ts {
inline constexpr std::size_t command_text_limit=65536;
inline constexpr std::size_t command_field_limit=64;
// The published InitServer schema has more than 64 fields. Keep other
// commands at their existing cap; the total 256-field storage is unchanged.
inline constexpr std::size_t initserver_field_limit=128;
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
// size, preserve caller's parameter order. For multi-row/options see
// build_multi_command_text. No allocation, no partial write, disjoint inputs/output.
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
// Borrowed lexical representation, not a notification classifier.
// The owner chooses named (command/notification) or response (key=value)
// using its protocol phase and routing table. Never guess from a bare token.
enum class CommandTextKind { named, response };
enum class CommandTextDialect { strict, server_empty_fields };
enum class CommandTextIssue : std::uint8_t {
    none,invalid_input,invalid_name,row_count,field_count,row_field_count,
    invalid_option,bare_field,invalid_key,invalid_value,duplicate_field,empty_row,incoming_option
};
inline constexpr std::size_t command_row_limit=64;
inline constexpr std::size_t command_total_field_limit=256;
// Column-oriented multi-parameters match managed TsCommand.BuildToString:
// shared fields once, then equal-length columns interleaved by row, then
// trailing options. Inputs contain unescaped values; option names omit '-'.
// Reject empty columns, unequal lengths, duplicate keys/options, and limits
// shared with the lexical parser. No allocation, no partial writes, no NUL.
// All inputs must remain stable and disjoint from output.
struct CommandColumn {std::string_view key;std::span<const std::string_view> values;};
[[nodiscard]] inline std::optional<std::size_t> build_multi_command_text(
    std::string_view command,std::span<const CommandField> shared,
    std::span<const CommandColumn> columns,std::span<const std::string_view> options,
    std::span<char> out) noexcept
{
    if(!command_detail::name(command)||shared.size()>command_field_limit||
        columns.size()>command_field_limit-shared.size()||
        options.size()>command_field_limit)return std::nullopt;
    const auto rows=columns.empty()?std::size_t{0}:columns.front().values.size();
    if(!columns.empty()&&(rows==0||rows>command_row_limit))return std::nullopt;
    if(shared.size()+rows*columns.size()>command_total_field_limit)return std::nullopt;
    std::size_t total=command.size();
    const auto add=[&](std::size_t n){
        if(n>command_text_limit-total)return false;
        total+=n;return true;
    };
    const auto field_size=[&](std::string_view key,std::string_view value){
        const auto n=command_detail::escaped_size(value);
        return n.has_value()&&add(2+key.size()+*n);
    };
    for(std::size_t i=0;i<shared.size();++i){
        const auto& f=shared[i];
        if(!command_detail::name(f.key))return std::nullopt;
        for(std::size_t j=0;j<i;++j)if(shared[j].key==f.key)return std::nullopt;
        if(!field_size(f.key,f.value))return std::nullopt;
    }
    for(std::size_t i=0;i<columns.size();++i){
        const auto& col=columns[i];
        if(!command_detail::name(col.key)||col.values.size()!=rows)return std::nullopt;
        for(const auto& f:shared)if(f.key==col.key)return std::nullopt;
        for(std::size_t j=0;j<i;++j)if(columns[j].key==col.key)return std::nullopt;
        for(const auto value:col.values)if(!field_size(col.key,value))return std::nullopt;
    }
    if(rows&&!add(rows-1))return std::nullopt;
    for(std::size_t i=0;i<options.size();++i){
        if(!command_detail::name(options[i]))return std::nullopt;
        for(std::size_t j=0;j<i;++j)if(options[i]==options[j])return std::nullopt;
        if(!add(2+options[i].size()))return std::nullopt;
    }
    if(out.size()<total)return std::nullopt;
    std::size_t cursor=0;
    const auto append=[&](std::string_view value){
        std::copy(value.begin(),value.end(),out.begin()+cursor);cursor+=value.size();
    };
    const auto write_field=[&](std::string_view key,std::string_view value){
        out[cursor++]=' ';append(key);out[cursor++]='=';
        cursor+=command_detail::write_escaped(value,out.subspan(cursor));
    };
    append(command);
    for(const auto& f:shared)write_field(f.key,f.value);
    for(std::size_t row=0;row<rows;++row){
        if(row)out[cursor++]='|';
        for(const auto& col:columns)write_field(col.key,col.values[row]);
    }
    for(const auto option:options){out[cursor++]=' ';out[cursor++]='-';append(option);}
    return cursor;
}
struct ParsedCommandRow {std::size_t first=0,count=0;};
struct ParsedCommandText {
    std::string_view name{};
    std::array<CommandField,command_total_field_limit> fields{};
    std::array<ParsedCommandRow,command_row_limit> rows{};
    std::array<std::string_view,command_field_limit> options{};
    std::size_t field_count=0,row_count=0,option_count=0;
};
namespace command_detail {
inline void skip_spaces(std::string_view& text) noexcept
{
    while(!text.empty()&&text.front()==' ')text.remove_prefix(1);
}
inline bool escaped_value(std::string_view value) noexcept
{
    for(std::size_t i=0;i<value.size();++i){
        if(value[i]=='\\'){
            if(++i==value.size()||!decode_code(value[i]))return false;
        }else if(!raw_byte_allowed(value[i])||value[i]==' '||value[i]=='|')return false;
    }
    return true;
}
}
// Bounded, allocation-free parsing. Values remain escaped borrowed views;
// use unescape_command_value for individual values. Preserve row/field
// order and explicit empties; no implicit first-row field propagation.
// Spaces around rows are accepted; empty rows, duplicate keys within a
// row and malformed escapes are rejected. With the server dialect, a
// bare token with a valid key is an empty field. Initserver uses this
// grammar even in the typed confirmation parser.
// Named options are accepted only at the end of the last row, not in responses.
// A name-only command or empty response has zero rows. On failure out is
// cleared; the original input must remain alive and unchanged on success.
[[nodiscard]] inline bool parse_command_text(std::string_view text,
    CommandTextKind kind,ParsedCommandText& out,CommandTextIssue* issue=nullptr,
    CommandTextDialect dialect=CommandTextDialect::strict) noexcept
{
    out={};
    if(issue)*issue=CommandTextIssue::none;
    const auto reject=[issue](CommandTextIssue reason){
        if(issue)*issue=reason;
        return false;
    };
    if((kind!=CommandTextKind::named&&kind!=CommandTextKind::response)||
        !valid_command_utf8(text))return reject(CommandTextIssue::invalid_input);
    ParsedCommandText parsed{};
    command_detail::skip_spaces(text);
    if(kind==CommandTextKind::named){
        const auto end=text.find(' ');
        parsed.name=text.substr(0,end);
        if(!command_detail::name(parsed.name))return reject(CommandTextIssue::invalid_name);
        text=end==std::string_view::npos?std::string_view{}:text.substr(end+1);
        command_detail::skip_spaces(text);
    }
    const bool initserver=kind==CommandTextKind::named&&parsed.name=="initserver";
    const auto row_limit=initserver?initserver_field_limit:command_field_limit;
    const bool bare_fields=initserver||dialect==CommandTextDialect::server_empty_fields;
    while(!text.empty()){
        if(parsed.row_count==parsed.rows.size())return reject(CommandTextIssue::row_count);
        const auto pipe=text.find('|');
        auto row=text.substr(0,pipe);
        command_detail::skip_spaces(row);
        const auto first=parsed.field_count;
        bool has_option=false;
        while(!row.empty()){
            const auto space=row.find(' ');
            const auto token=row.substr(0,space);
            row=space==std::string_view::npos?std::string_view{}:row.substr(space+1);
            command_detail::skip_spaces(row);
            if(token.front()=='-'){
                if(kind!=CommandTextKind::named||pipe!=std::string_view::npos||
                    parsed.option_count==parsed.options.size())return reject(CommandTextIssue::invalid_option);
                const auto option=token.substr(1);
                if(!command_detail::name(option))return reject(CommandTextIssue::invalid_option);
                for(std::size_t i=0;i<parsed.option_count;++i)
                    if(parsed.options[i]==option)return reject(CommandTextIssue::invalid_option);
                parsed.options[parsed.option_count++]=option;
                has_option=true;
                continue;
            }
            if(has_option)return reject(CommandTextIssue::invalid_option);
            if(parsed.field_count==parsed.fields.size())return reject(CommandTextIssue::field_count);
            if(parsed.field_count-first==row_limit)return reject(CommandTextIssue::row_field_count);
            const auto equal=token.find('=');
            if(equal==std::string_view::npos&&!bare_fields)return reject(CommandTextIssue::bare_field);
            const auto key=token.substr(0,equal);
            const auto value=equal==std::string_view::npos?std::string_view{}:token.substr(equal+1);
            // The managed ClientInfo response has this exact mixed-case
            // key. Do not relax outgoing names or arbitrary incoming keys.
            const bool clientinfo_row=kind==CommandTextKind::response||
                (kind==CommandTextKind::named&&parsed.name=="notifyclientinfo"&&
                    dialect==CommandTextDialect::server_empty_fields);
            const bool known_response_key=clientinfo_row&&key=="client_base64HashClientUID";
            if(!command_detail::name(key)&&!known_response_key)return reject(CommandTextIssue::invalid_key);
            if(!command_detail::escaped_value(value))return reject(CommandTextIssue::invalid_value);
            for(std::size_t i=first;i<parsed.field_count;++i)
                if(parsed.fields[i].key==key)return reject(CommandTextIssue::duplicate_field);
            parsed.fields[parsed.field_count++]={key,value};
        }
        const auto count=parsed.field_count-first;
        if(count==0){
            // An option-only command is legal; an empty data row is not.
            if(!has_option||parsed.row_count!=0||pipe!=std::string_view::npos)return reject(CommandTextIssue::empty_row);
        }else parsed.rows[parsed.row_count++]={first,count};
        if(pipe==std::string_view::npos)break;
        text.remove_prefix(pipe+1);
        command_detail::skip_spaces(text);
        if(text.empty())return reject(CommandTextIssue::empty_row);
    }
    out=parsed;
    return true;
}
// Match the managed Deserializer's first-row shared prefix: only leading
// keys absent from ALL later rows are shared. Stop at the first key
// appearing anywhere later; do not infer common fields after that point.
// Validate row metadata before indexing. Parsed field views remain borrowed.
[[nodiscard]] inline std::optional<std::size_t> shared_command_prefix(
    const ParsedCommandText& parsed) noexcept
{
    if(parsed.row_count>parsed.rows.size()||parsed.field_count>parsed.fields.size())
        return std::nullopt;
    std::size_t cursor=0;
    for(std::size_t i=0;i<parsed.row_count;++i){
        const auto row=parsed.rows[i];
        if(row.first!=cursor||row.count==0||row.count>command_field_limit||
            row.count>parsed.field_count-cursor)return std::nullopt;
        cursor+=row.count;
    }
    if(cursor!=parsed.field_count)return std::nullopt;
    if(parsed.row_count<2)return std::size_t{0};
    const auto first_count=parsed.rows[0].count;
    for(std::size_t i=0;i<first_count;++i){
        for(std::size_t j=first_count;j<parsed.field_count;++j)
            if(parsed.fields[i].key==parsed.fields[j].key)return i;
    }
    return first_count;
}
// Expand one requested row into caller storage, keeping the shared prefix
// before its own fields. Row zero is unchanged. No copying of string data,
// no heap allocation, no partial write on rejection. The input must be
// a successful lexical parse and output must not alias its field array.
// Only use this for message schemas with managed shared-field semantics;
// this is not authentication, typed conversion or notification dispatch.
[[nodiscard]] inline std::optional<std::size_t> expand_shared_command_row(
    const ParsedCommandText& parsed,std::size_t row_index,
    std::span<CommandField> out) noexcept
{
    const auto prefix=shared_command_prefix(parsed);
    if(!prefix||row_index>=parsed.row_count)return std::nullopt;
    const auto row=parsed.rows[row_index];
    const auto inherited=row_index==0?std::size_t{0}:*prefix;
    if(inherited+row.count>command_field_limit||out.size()<inherited+row.count)
        return std::nullopt;
    std::copy_n(parsed.fields.begin(),inherited,out.begin());
    std::copy_n(parsed.fields.begin()+row.first,row.count,out.begin()+inherited);
    return inherited+row.count;
}
} // namespace mssv::ts
#endif
