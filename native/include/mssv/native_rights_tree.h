// Licensed under the Open Software License v. 3.0.
#pragma once
#include <array>
#include <bitset>
#include <cstddef>
#include <optional>
#include <span>

namespace mssv {
// Resolved RightsManager::FlattenRules + ProcessNode boundary.
// The parser must resolve group includes and wildcard declarations to the
// registered right IDs, and compute actual matcher results (OR within node).
// The owner supplies immutable, topologically ordered rules and match bits.
// Unsupported predicates, TOML parsing, transport identity and grant-source
// validation remain outside this boundary. Never treat missing match data
// as true. No implicit localhost or administrative grant.
template<std::size_t MaxRules=128,std::size_t MaxRights=512>
class NativeRightsTree final {
    static_assert(MaxRules>0&&MaxRules<=1024&&MaxRights>0&&MaxRights<=4096);
public:
    using Mask=std::bitset<MaxRights>;
    static constexpr std::size_t root_parent=MaxRules;
    struct Rule {
        std::size_t parent=root_parent;
        Mask add{},deny{},resolved_groups{};
    };
    void clear()noexcept{count_=0;registered_.reset();}
    [[nodiscard]] bool load(std::span<const Rule> rules,Mask registered)noexcept {
        clear();
        if(rules.empty()||rules.size()>MaxRules||rules[0].parent!=root_parent)return false;
        for(std::size_t i=0;i<rules.size();++i){
            const auto& rule=rules[i];
            if((i&&rule.parent>=i)||
                ((rule.add|rule.deny|rule.resolved_groups)&~registered).any())return false;
            const auto inherited=i?nodes_[rule.parent].effective:Mask{};
            // Normalize first, then MergeGroups(parent/includes). A local
            // deny removes the inherited and included grant on this path,
            // not the independent grants of another matching sibling.
            nodes_[i]={rule.parent,(inherited|rule.resolved_groups|rule.add)&~rule.deny};
        }
        registered_=registered;count_=rules.size();return true;
    }
    [[nodiscard]] bool ready()const noexcept{return count_!=0;}
    [[nodiscard]] std::optional<Mask> evaluate(std::span<const bool> matched)const noexcept {
        if(!ready()||matched.size()!=count_)return {};
        std::array<bool,MaxRules> active{},has_child{};
        for(std::size_t i=0;i<count_;++i){
            const auto parent=nodes_[i].parent;
            active[i]=matched[i]&&(i==0||active[parent]);
            if(i&&active[i])has_child[parent]=true;
        }
        Mask result;
        for(std::size_t i=0;i<count_;++i)
            if(active[i]&&!has_child[i])result|=nodes_[i].effective;
        return result;
    }
    [[nodiscard]] bool permits(std::span<const bool> matched,Mask requested)const noexcept {
        if(requested.none()||(requested&~registered_).any())return false;
        const auto granted=evaluate(matched);
        return granted&&(*granted&requested)==requested;
    }
private:
    struct Node {std::size_t parent=root_parent;Mask effective{};};
    std::array<Node,MaxRules> nodes_{};
    Mask registered_{};
    std::size_t count_=0;
};
}
