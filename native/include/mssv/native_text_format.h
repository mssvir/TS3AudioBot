// TS3AudioBot - An advanced Musicbot for Teamspeak 3
// Copyright (C) 2017 TS3AudioBot contributors
// Port of CommandSystem/Text and history message formatting. OSL-3.0.
#pragma once
#include "mssv/native_json.h"
#include <algorithm>
#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>
namespace mssv {
struct NativeTextColor{
    std::uint8_t r=0,g=0,b=0;bool transparent=false;
    bool operator==(const NativeTextColor&)const noexcept=default;
    [[nodiscard]] std::string opening()const{
        if(transparent)return "[COLOR=transparent]";
        constexpr std::string_view hex="0123456789ABCDEF";
        auto doubled=[](unsigned n){return (n&15)==(n>>4);};
        std::string value="#";
        if(doubled(r)&&doubled(g)&&doubled(b)){for(auto n:{r,g,b})value.push_back(hex[n&15]);}
        else for(auto n:{r,g,b}){value.push_back(hex[n>>4]);value.push_back(hex[n&15]);}
        struct Named{std::uint8_t r,g,b;std::string_view name;};
        constexpr Named names[]={{0,255,255,"aqua"},{240,255,255,"azure"},{245,245,220,"beige"},
            {255,228,196,"bisque"},{0,0,0,"black"},{0,0,255,"blue"},{165,42,42,"brown"},
            {255,127,80,"coral"},{0,255,255,"cyan"},{255,215,0,"gold"},{128,128,128,"gray"},
            {0,128,0,"green"},{75,0,130,"indigo"},{255,255,240,"ivory"},{240,230,140,"khaki"},
            {0,255,0,"lime"},{250,240,230,"linen"},{128,0,0,"maroon"},{0,0,128,"navy"},
            {128,128,0,"olive"},{255,165,0,"orange"},{218,112,214,"orchid"},{205,133,63,"peru"},
            {255,192,203,"pink"},{221,160,221,"plum"},{128,0,128,"purple"},{255,0,0,"red"},
            {250,128,114,"salmon"},{160,82,45,"sienna"},{192,192,192,"silver"},{255,250,250,"snow"},
            {210,180,140,"tan"},{0,128,128,"teal"},{255,99,71,"tomato"},{238,130,238,"violet"},
            {245,222,179,"wheat"},{255,255,255,"white"},{255,255,0,"yellow"}};
        for(auto n:names)if(r==n.r&&g==n.g&&b==n.b&&n.name.size()<value.size())value=n.name;
        return "[COLOR="+value+"]";
    }
};
enum class NativeTextFlag:std::uint8_t{none=0,color=1,underline=2,strike=4,italic=8,bold=16};
struct NativeTextMod{
    std::uint8_t flags=0;std::optional<NativeTextColor> color;
    [[nodiscard]] NativeTextMod with(NativeTextFlag f)const{
        auto x=*this;x.flags|=static_cast<std::uint8_t>(f);return x;
    }
    [[nodiscard]] NativeTextMod with_color(NativeTextColor c)const{
        auto x=with(NativeTextFlag::color);x.color=c;return x;
    }
    bool operator==(const NativeTextMod&)const noexcept=default;
};
struct NativeAppliedTextMod{std::string text;NativeTextMod mod;};
class NativeTextModBuilder{
    std::string out_;NativeTextMod current_;bool styled_;
    static constexpr std::array<unsigned,5> order{16,8,4,2,1};
    static constexpr std::array<std::string_view,5> open{"[B]","[I]","[S]","[U]",""};
    static constexpr std::array<std::string_view,5> close{"[/B]","[/I]","[/S]","[/U]","[/COLOR]"};
    void transition(NativeTextMod next){
        if(!next.color)next.flags&=~1;
        // Common outer tag prefix; close and reopen inner tags to avoid
        // invalid nesting when an outer modifier changes.
        std::array<unsigned,5> a{},b{};std::size_t na=0,nb=0;
        for(auto bit:order){if(current_.flags&bit)a[na++]=bit;if(next.flags&bit)b[nb++]=bit;}
        std::size_t common=0;
        while(common<na&&common<nb&&a[common]==b[common]&&(a[common]!=1||current_.color==next.color))++common;
        for(auto i=na;i>common;--i){auto pos=std::find(order.begin(),order.end(),a[i-1])-order.begin();out_+=close[pos];}
        for(auto i=common;i<nb;++i){
            auto pos=std::find(order.begin(),order.end(),b[i])-order.begin();
            if(b[i]==1)out_+=next.color->opening();else out_+=open[pos];
        }
        current_=next;
    }
public:
    explicit NativeTextModBuilder(bool styled=true):styled_(styled){}
    void append(std::string_view text,NativeTextMod mod={}){
        if(text.empty())return;
        if(styled_)transition(mod);
        out_+=text;
    }
    void append(const NativeAppliedTextMod& text){append(text.text,text.mod);}
    void append_line(const NativeAppliedTextMod& text){append(text);out_+='\n';}
    // Managed styled formatter replaces numeric placeholders in encounter
    // order; this port deliberately uses explicit indices and rejects invalid ones.
    [[nodiscard]] bool append_format(const NativeAppliedTextMod& format,std::span<const NativeAppliedTextMod> arguments){
        auto staged=*this;std::string_view text=format.text;
        while(!text.empty()){
            auto at=text.find('{');if(at==text.npos){staged.append(text,format.mod);break;}
            staged.append(text.substr(0,at),format.mod);text.remove_prefix(at);
            if(text.starts_with("{{")){staged.append("{",format.mod);text.remove_prefix(2);continue;}
            auto end=text.find('}');if(end==text.npos)return false;
            auto key=text.substr(1,end-1);std::size_t index=0;
            auto r=std::from_chars(key.data(),key.data()+key.size(),index);
            if(key.empty()||r.ec!=std::errc{}||r.ptr!=key.data()+key.size()||index>=arguments.size())return false;
            staged.append(arguments[index]);text.remove_prefix(end+1);
        }
        *this=std::move(staged);return true;
    }
    [[nodiscard]] std::string finish()const{auto copy=*this;if(copy.styled_)copy.transition({});return copy.out_;}
};
enum class NativeLongTextBehaviour{split,split_hard,drop};
inline bool native_ts_double_char(unsigned char c)noexcept{
    return c==' '||c=='/'||c=='|'||c=='\\'||c=='\n'||c=='\r'||c=='\f'||c=='\t'||c=='\v';
}
inline std::optional<std::size_t> native_ts_token_length(std::string_view text){
    std::size_t tokens=0;
    for(std::size_t p=0;p<text.size();){
        auto start=p;std::uint32_t cp;if(!native_json_detail::utf8_unit(text,p,cp)||cp==0)return {};
        tokens+=p-start+(cp<128&&native_ts_double_char(static_cast<unsigned char>(cp))?1:0);
    }
    return tokens;
}
inline std::optional<std::size_t> native_ts_fit(std::string_view text,std::size_t budget){
    std::size_t tokens=0;
    for(std::size_t p=0;p<text.size();){
        auto start=p;std::uint32_t cp;if(!native_json_detail::utf8_unit(text,p,cp)||cp==0)return {};
        auto cost=p-start+(cp<128&&native_ts_double_char(static_cast<unsigned char>(cp))?1:0);
        if(cost>budget-tokens)return start;
        tokens+=cost;
    }
    return text.size();
}
inline std::optional<std::vector<std::string>> native_split_text(std::string_view text,
    NativeLongTextBehaviour mode,std::size_t max_message,std::size_t limit=4096){
    if(max_message<4||text.size()>1024*1024||!native_ts_token_length(text))return {};
    std::vector<std::string> result;if(!limit)return result;
    if(text.empty()){result.emplace_back();return result;}
    while(!text.empty()&&result.size()<limit){
        auto fit=native_ts_fit(text,max_message);if(!fit||!*fit)return {};
        auto end=*fit;
        if(end<text.size()){
            if(mode==NativeLongTextBehaviour::drop)return std::vector<std::string>{};
            if(mode==NativeLongTextBehaviour::split){
                for(auto sep:{'\n',',',' '}){auto pos=text.substr(0,end).rfind(sep);if(pos!=text.npos&&pos>0){end=pos+1;break;}}
            }
        }
        result.emplace_back(text.substr(0,end));text.remove_prefix(end);
    }
    return result;
}
// Most recent entry first on input, last on output. Every emitted line
// includes its escaped newline in the budget. Unlike managed substring
// counting, non-ASCII text is measured in actual UTF-8 bytes.
inline std::optional<std::string> native_history_format(std::span<const std::string> newest_first,std::size_t budget){
    if(newest_first.empty())return std::string("Nothing found!");
    struct Line{std::string_view text;std::size_t full,allocated;};
    std::vector<Line> lines;
    auto spare=budget;
    for(auto& text:newest_first){
        auto cost=native_ts_token_length(text);if(!cost)return {};
        auto base=std::min<std::size_t>(*cost,38);
        if(spare<2||base>spare-2)break;
        lines.push_back({text,*cost,base});spare-=base+2;
    }
    for(std::size_t i=0;i<lines.size();++i){
        auto& line=lines[i];auto bonus=std::min(spare/(lines.size()-i),line.full-line.allocated);
        line.allocated+=bonus;spare-=bonus;
    }
    std::string result;
    for(auto it=lines.rbegin();it!=lines.rend();++it){auto n=native_ts_fit(it->text,it->allocated);if(!n)return {};
        result.append(it->text.substr(0,*n));result+='\n';}
    return result;
}
} // namespace mssv
