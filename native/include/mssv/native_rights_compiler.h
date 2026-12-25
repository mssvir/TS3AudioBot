// TS3AudioBot - An advanced Musicbot for Teamspeak 3
// Copyright (C) 2017 TS3AudioBot contributors
// Port of RightsManager normalization/group flattening and RightsDecl includes.
// Licensed under the Open Software License v. 3.0.
#pragma once
#include "mssv/native_rights_tree.h"
#include <algorithm>
#include <array>
#include <cstddef>
#include <optional>
#include <span>
#include <string_view>

namespace mssv {
// Consumes typed declarations from a future strict TOML reader. Group IDs
// are resolved below by scope/name; no network, implicit grants or file I/O.
// Exact registered names are mapped to the same bit positions as RightsTree.
template<std::size_t MaxRules=128, std::size_t MaxRights=512, std::size_t MaxGroups=128>
class NativeRightsCompiler {
    static_assert(MaxGroups>0 && MaxGroups<=512);
public:
    using Tree=NativeRightsTree<MaxRules,MaxRights>;
    using Mask=typename Tree::Mask;
    using Names=std::span<const std::string_view>;
    struct Declaration { Names add{},deny{},includes{}; };
    struct Rule { std::size_t parent=Tree::root_parent; Declaration declaration{}; };
    struct Group { std::size_t scope=0; std::string_view name; Declaration declaration{}; };
    static constexpr std::size_t max_terms=512, max_name=256;
    // The returned tree is ready only on complete success. The source must
    // be parsed without unknown keys before passing it here. Matching flags
    // are still supplied separately by the trusted context owner.
    [[nodiscard]] static std::optional<Tree> compile(
        Names registered,std::span<const Rule> rules,std::span<const Group> groups) {
        if(registered.size()>MaxRights||rules.empty()||rules.size()>MaxRules||
            groups.size()>MaxGroups||rules[0].parent!=Tree::root_parent)return {};
        NativeRightsCompiler c(registered,rules,groups);
        if(!c.validate())return {};
        for(std::size_t i=0;i<groups.size();++i)
            if(!c.flatten_group(i))return {};
        std::array<typename Tree::Rule,MaxRules> resolved{};
        for(std::size_t i=0;i<rules.size();++i){
            auto& out=resolved[i];
            out.parent=rules[i].parent;
            const auto& d=rules[i].declaration;
            if(!c.expand(d.add,out.add,true)||!c.expand(d.deny,out.deny,true)||
                !c.include_mask(d.includes,i,out.resolved_groups))return {};
        }
        Mask all;
        for(std::size_t i=0;i<registered.size();++i)all.set(i);
        Tree result;
        if(!result.load(std::span<const typename Tree::Rule>(resolved.data(),rules.size()),all))return {};
        return result;
    }
private:
    Names names_;
    std::span<const Rule> rules_;
    std::span<const Group> groups_;
    std::array<Mask,MaxGroups> flattened_{};
    std::array<unsigned char,MaxGroups> visit_{};
    NativeRightsCompiler(Names names,std::span<const Rule> rules,std::span<const Group> groups)
        :names_(names),rules_(rules),groups_(groups){}
    static bool valid_name(std::string_view s)noexcept{
        return !s.empty()&&s.size()<=max_name&&s.find('\0')==s.npos;
    }
    static bool bounded(const Declaration& d)noexcept{
        return d.add.size()<=max_terms&&d.deny.size()<=max_terms&&d.includes.size()<=MaxGroups;
    }
    [[nodiscard]] bool validate()const noexcept{
        for(std::size_t i=0;i<names_.size();++i){
            if(!valid_name(names_[i])||names_[i].find('*')!=std::string_view::npos)return false;
            for(std::size_t j=0;j<i;++j)if(names_[i]==names_[j])return false;
        }
        for(std::size_t i=0;i<rules_.size();++i)
            if((i&&rules_[i].parent>=i)||!bounded(rules_[i].declaration))return false;
        for(std::size_t i=0;i<groups_.size();++i){
            const auto& g=groups_[i];
            if(g.scope>=rules_.size()||!valid_name(g.name)||g.name.front()!='$'||!bounded(g.declaration))return false;
            // Managed ValidateUniqueGroupNames forbids shadowing ancestors
            // and duplicates in one scope; sibling scopes may reuse names.
            for(std::size_t j=0;j<i;++j)
                if(g.name==groups_[j].name&&(ancestor(g.scope,groups_[j].scope)||ancestor(groups_[j].scope,g.scope)))return false;
        }
        return true;
    }
    [[nodiscard]] bool ancestor(std::size_t scope,std::size_t target)const noexcept{
        for(;;){
            if(scope==target)return true;
            if(scope==0)return false;
            scope=rules_[scope].parent;
        }
    }
    [[nodiscard]] std::optional<std::size_t> find_group(std::size_t scope,std::string_view name)const noexcept{
        if(!valid_name(name))return {};
        for(;;){
            for(std::size_t i=0;i<groups_.size();++i)
                if(groups_[i].scope==scope&&groups_[i].name==name)return i;
            if(scope==0)return {};
            scope=rules_[scope].parent;
        }
    }
    [[nodiscard]] bool expand(Names terms,Mask& result,bool allow_wildcards)const noexcept{
        for(auto term:terms){
            if(!valid_name(term))return false;
            auto star=term.find('*');
            if(star==term.npos){
                auto it=std::find(names_.begin(),names_.end(),term);
                // Managed warns on unknown rights; fail closed rather than
                // lose an unresolved deny or silently widen permissions.
                if(it==names_.end())return false;
                result.set(static_cast<std::size_t>(it-names_.begin()));
            }else{
                // Managed only normalizes rule declarations, not groups.
                // Reject ambiguous group wildcards instead of granting rights.
                if(!allow_wildcards||star+1!=term.size())return false;
                if(star==0){for(std::size_t i=0;i<names_.size();++i)result.set(i);continue;}
                if(star<2||term[star-1]!='.')return false;
                const auto prefix=term.substr(0,star);
                const auto legacy_prefix=term.substr(0,star-1);
                for(std::size_t i=0;i<names_.size();++i){
                    // Legacy includes the base command itself. Include it
                    // plus its dot-delimited children, but fail closed on
                    // an unrelated prefix (cmd.helpful vs cmd.help.*).
                    const bool member=names_[i]==legacy_prefix||names_[i].starts_with(prefix);
                    if(names_[i].starts_with(legacy_prefix)&&!member)return false;
                    if(member)result.set(i);
                }
            }
        }
        return true;
    }
    [[nodiscard]] bool flatten_group(std::size_t i)noexcept{
        if(visit_[i]==2)return true;
        if(visit_[i]==1)return false;
        visit_[i]=1;
        const auto& g=groups_[i];
        Mask add,deny,includes;
        if(!expand(g.declaration.add,add,false)||!expand(g.declaration.deny,deny,false)||
            (add&deny).any()||!include_mask(g.declaration.includes,g.scope,includes))return false;
        flattened_[i]=(includes&~deny)|add;
        visit_[i]=2;
        return true;
    }
    [[nodiscard]] bool include_mask(Names includes,std::size_t scope,Mask& mask)noexcept{
        for(auto name:includes){
            auto id=find_group(scope,name);
            if(!id||!flatten_group(*id))return false;
            mask|=flattened_[*id];
        }
        return true;
    }
};
} // namespace mssv
