// Licensed under the Open Software License v. 3.0.
#pragma once
#include "mssv/native_toml.h"
#include "mssv/native_rights_compiler.h"
#include "mssv/native_rights_matchers.h"
#include <memory>
#include <functional>
#include <set>
#include <vector>
namespace mssv {
namespace native_rights_config_detail {
using N=NativeConfigNode;
using Names=std::vector<std::string_view>;
template<class T,class Convert>
bool read_array(const N& n,std::vector<T>& output,Convert convert){
    auto append=[&](const N& item){auto v=convert(item);if(!v||output.size()>=512)return false;output.push_back(*v);return true;};
    if(auto a=n.array()){for(auto& x:*a)if(!append(x))return false;return true;}
    return append(n);
}
inline std::optional<std::string_view> text(const N& n){
    auto s=std::get_if<std::string>(&n.value);
    if(!s||s->empty()||s->size()>4096||s->find('\0')!=s->npos)return {};
    return *s;
}
inline std::optional<std::uint64_t> id(const N& n){
    auto p=std::get_if<std::int64_t>(&n.value);
    if(!p||*p<0)return {};
    return static_cast<std::uint64_t>(*p);
}
inline std::optional<std::uint32_t> visibility(const N& n){
    auto s=text(n);if(!s)return {};
    std::string v(*s);for(auto& c:v)if(c>='A'&&c<='Z')c=static_cast<char>(c+32);
    if(v=="private")return 1;
    if(v=="channel")return 2;
    if(v=="server")return 3;
    return {};
}
inline std::string_view trim(std::string_view s){
    while(!s.empty()&&(s.front()==' '||s.front()=='\t'))s.remove_prefix(1);
    while(!s.empty()&&(s.back()==' '||s.back()=='\t'))s.remove_suffix(1);
    return s;
}
using PermissionLookup=std::function<std::optional<std::uint32_t>(std::string_view)>;
using IpLookup=std::function<std::optional<NativeRightsIp>(std::string_view)>;
inline std::optional<PermissionRule> permission(const N& n,const PermissionLookup& lookup){
    auto text_value=text(n);if(!text_value||!lookup)return {};
    auto exp=trim(*text_value);auto name_end=exp.find_first_of(" \t<>=!");
    if(name_end==exp.npos)return {};
    auto name=exp.substr(0,name_end);if(name.empty())return {};
    for(auto c:name)if(!((c>='a'&&c<='z')||(c>='A'&&c<='Z')||(c>='0'&&c<='9')||c=='_'))return {};
    auto pid=lookup(name);if(!pid)return {};
    exp=trim(exp.substr(name_end));PermissionCompare op;
    if(exp.starts_with(">=")){op=PermissionCompare::greater_equal;exp.remove_prefix(2);}
    else if(exp.starts_with("<=")){op=PermissionCompare::less_equal;exp.remove_prefix(2);}
    else if(exp.starts_with("!=")){op=PermissionCompare::not_equal;exp.remove_prefix(2);}
    else if(exp.starts_with("=")){op=PermissionCompare::equal;exp.remove_prefix(1);}
    else if(exp.starts_with(">")){op=PermissionCompare::greater;exp.remove_prefix(1);}
    else if(exp.starts_with("<")){op=PermissionCompare::less;exp.remove_prefix(1);}
    else return {};
    exp=trim(exp);std::int32_t value=0;
    if(exp=="true")value=1;
    else if(exp!="false"){
        if(exp.empty())return {};
        auto r=std::from_chars(exp.data(),exp.data()+exp.size(),value);
        if(r.ec!=std::errc{}||r.ptr!=exp.data()+exp.size())return {};
    }
    return PermissionRule{*pid,op,value};
}
struct Decl{Names add,deny,include;};
inline bool decl_key(Decl& d,std::string_view key,const N& n){
    if(key=="+")return read_array(n,d.add,text);
    if(key=="-")return read_array(n,d.deny,text);
    if(key=="include")return read_array(n,d.include,text);
    return false;
}
struct Match{
    template<class T>using Field=std::optional<std::vector<T>>;
    Field<std::string_view> hosts,bots,uids,tokens;
    Field<std::uint64_t> server_groups,channel_groups;
    Field<std::uint32_t> visibilities;
    Field<NativeRightsIp> ips;
    Field<PermissionRule> permissions;
    std::optional<bool> is_api;
    template<class T>static std::optional<std::span<const T>> view(const Field<T>& f){
        if(!f)return {};
        return std::span<const T>(*f);
    }
    NativeRightsMatchers as_view()const{
        return {view(hosts),view(bots),view(uids),view(tokens),view(server_groups),view(channel_groups),
            view(visibilities),view(ips),view(permissions),is_api};
    }
};
}
template<std::size_t MaxRules=128,std::size_t MaxRights=512,std::size_t MaxGroups=128>
class NativeRightsPolicy {
    using Compiler=NativeRightsCompiler<MaxRules,MaxRights,MaxGroups>;
    using Tree=typename Compiler::Tree;
    using D=native_rights_config_detail::Decl;
    using M=native_rights_config_detail::Match;
    using N=NativeConfigNode;
    struct ParsedRule{std::size_t parent;D decl;M match;};
    struct ParsedGroup{std::size_t scope;std::string_view name;D decl;};
    // Views in parsed matchers borrow the immutable document, which has
    // stable ownership even when the policy is moved/copied.
    std::shared_ptr<const N> document_;
    std::vector<std::string> registered_;
    std::vector<ParsedRule> rules_;
    std::vector<ParsedGroup> groups_;
    Tree tree_;
    bool parse_rule(const N& n,std::size_t parent,const native_rights_config_detail::PermissionLookup& perm,
        const native_rights_config_detail::IpLookup& ip,std::size_t depth){
        using namespace native_rights_config_detail;
        if(depth>32||rules_.size()>=MaxRules||!n.table())return false;
        auto idx=rules_.size();rules_.push_back({parent,{},{}});
        // Reserve MaxRules before parsing; references remain stable.
        auto& current=rules_[idx];
        auto fill=[](const N& node,auto& field,auto conv){field.emplace();return read_array(node,*field,conv);};
        for(auto& [key,v]:*n.table()){
            if(key=="+"||key=="-"||key=="include"){if(!decl_key(current.decl,key,v))return false;}
            else if(key=="host"){if(!fill(v,current.match.hosts,text))return false;}
            else if(key=="bot"){if(!fill(v,current.match.bots,text))return false;}
            else if(key=="useruid"){if(!fill(v,current.match.uids,text))return false;}
            else if(key=="apitoken"){if(!fill(v,current.match.tokens,text))return false;}
            else if(key=="groupid"){if(!fill(v,current.match.server_groups,id))return false;}
            else if(key=="channelgroupid"){if(!fill(v,current.match.channel_groups,id))return false;}
            else if(key=="visibility"){if(!fill(v,current.match.visibilities,visibility))return false;}
            else if(key=="isapi"){
                auto b=std::get_if<bool>(&v.value);if(!b)return false;current.match.is_api=*b;
            }else if(key=="ip"){
                if(!fill(v,current.match.ips,[&](const N& x)->std::optional<NativeRightsIp>{
                    auto s=text(x);if(!s||!ip)return {};auto result=ip(*s);if(!result||!result->valid())return {};return result;
                }))return false;
            }else if(key=="perm"){
                if(!fill(v,current.match.permissions,[&](const N& x){return permission(x,perm);}))return false;
                std::set<std::uint32_t> ids;for(auto& p:*current.match.permissions)if(!ids.insert(p.id).second)return false;
            }else if(key=="rule"){
                auto children=v.array();if(!children)return false;
                for(auto& child:*children)if(!parse_rule(child,idx,perm,ip,depth+1))return false;
            }else if(key.starts_with("$")){
                if(!v.table()||groups_.size()>=MaxGroups)return false;
                ParsedGroup g{idx,key,{}};
                for(auto& [k,x]:*v.table())if(!decl_key(g.decl,k,x))return false;
                groups_.push_back(std::move(g));
            }else return false;
        }
        // Validate matcher data without treating this dummy context as a
        // real caller. A false match is valid; nullopt means malformed.
        return match_native_rights(current.match.as_view(),NativeRightsContext{}).has_value();
    }
public:
    using PermissionLookup=native_rights_config_detail::PermissionLookup;
    using IpLookup=native_rights_config_detail::IpLookup;
    using Mask=typename Tree::Mask;
    [[nodiscard]] static std::optional<NativeRightsPolicy> load(std::string_view toml,
        std::span<const std::string_view> registered,const PermissionLookup& permission_lookup,const IpLookup& ip_lookup){
        auto doc=NativeTomlParser::parse(toml);if(!doc||registered.empty()||registered.size()>MaxRights)return {};
        NativeRightsPolicy p;p.document_=std::make_shared<const N>(std::move(*doc));
        p.rules_.reserve(MaxRules);p.groups_.reserve(MaxGroups);
        if(!p.parse_rule(*p.document_,Tree::root_parent,permission_lookup,ip_lookup,0))return {};
        std::vector<typename Compiler::Rule> rules;
        std::vector<typename Compiler::Group> groups;
        for(auto& r:p.rules_)rules.push_back({r.parent,{r.decl.add,r.decl.deny,r.decl.include}});
        for(auto& g:p.groups_)groups.push_back({g.scope,g.name,{g.decl.add,g.decl.deny,g.decl.include}});
        auto tree=Compiler::compile(registered,rules,groups);if(!tree)return {};
        p.tree_=std::move(*tree);
        for(auto name:registered)p.registered_.emplace_back(name);
        return p;
    }
    [[nodiscard]] std::optional<Mask> evaluate(const NativeRightsContext& context)const{
        // Fail closed on absent transport provenance. Caller still must
        // authenticate the context and resolve permission precedence.
        if(!context.is_api)return {};
        std::array<bool,MaxRules> matched{};
        for(std::size_t i=0;i<rules_.size();++i){
            auto m=match_native_rights(rules_[i].match.as_view(),context);
            if(!m)return {};
            matched[i]=*m;
        }
        return tree_.evaluate(std::span<const bool>(matched.data(),rules_.size()));
    }
    [[nodiscard]] bool permits(const NativeRightsContext& context,std::string_view right)const{
        auto i=std::find(registered_.begin(),registered_.end(),right);if(i==registered_.end())return false;
        auto mask=evaluate(context);return mask&&mask->test(static_cast<std::size_t>(i-registered_.begin()));
    }
    [[nodiscard]] bool permits_mask(const Mask& granted,std::string_view right)const noexcept{
        auto i=std::find(registered_.begin(),registered_.end(),right);
        return i!=registered_.end()&&granted.test(static_cast<std::size_t>(i-registered_.begin()));
    }
    // A configured but empty matcher cannot match. A nonempty matcher
    // needs evidence of the corresponding field (or its known absence)
    // from the trusted owner. Missing evidence must not skip a deny branch.
    struct Evidence {
        bool host=false,bot=false,uid=false,server_groups=false,channel_group=false,
             visibility=false,api_ip=false,api_token=false,permissions=false;
    };
    [[nodiscard]] std::optional<Mask> evaluate_complete(const NativeRightsContext& c,const Evidence& e)const{
        if(!c.is_api)return {};
        auto need=[](const auto& field,bool available){return !field||field->empty()||available;};
        for(const auto& r:rules_){
            const auto& m=r.match;
            if(!need(m.hosts,e.host)||!need(m.bots,e.bot)||!need(m.uids,e.uid)||
                !need(m.server_groups,e.server_groups)||!need(m.channel_groups,e.channel_group)||
                !need(m.visibilities,e.visibility)||!need(m.permissions,e.permissions)||
                (*c.is_api&&(!need(m.ips,e.api_ip)||!need(m.tokens,e.api_token))))return {};
        }
        return evaluate(c);
    }
    [[nodiscard]] bool needs_server_groups()const noexcept{
        return std::any_of(rules_.begin(),rules_.end(),[](const auto& r){return r.match.server_groups.has_value();});
    }
    [[nodiscard]] bool needs_channel_group()const noexcept{
        return std::any_of(rules_.begin(),rules_.end(),[](const auto& r){return r.match.channel_groups.has_value();});
    }
    [[nodiscard]] std::vector<std::uint32_t> needed_permissions()const{
        std::set<std::uint32_t> ids;
        for(auto& r:rules_)if(r.match.permissions)for(auto& p:*r.match.permissions)ids.insert(p.id);
        return {ids.begin(),ids.end()};
    }
};
} // namespace mssv
