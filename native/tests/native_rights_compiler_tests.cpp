// Licensed under the Open Software License v. 3.0.
#include "mssv/native_rights_compiler.h"
#include <array>
#include <cassert>
#include <iostream>
using namespace mssv;
int main(){
    using C=NativeRightsCompiler<8,8,8>;
    using V=std::string_view;
    const std::array<V,3> registered{"cmd.play","cmd.stop","admin.read"};
    const std::array<V,1> play{"cmd.play"},stop{"cmd.stop"},admin{"admin.read"};
    const std::array<V,1> wildcard{"cmd.*"},base{"$base"},nested{"$nested"},missing{"$missing"};
    const std::array<C::Group,2> groups{{
        {0,"$base",{{}, {}, {}}},
        {0,"$nested",{admin,stop,base}}
    }};
    auto g=groups;
    g[0].declaration.add=play;
    const std::array<C::Rule,3> rules{{
        {C::Tree::root_parent,{{},{},base}},
        {0,{{},play,nested}},
        {0,{wildcard,{}, {}}}
    }};
    auto tree=C::compile(registered,rules,g);
    assert(tree && tree->ready());
    std::array<bool,3> matches{true,true,false};
    auto rights=tree->evaluate(matches);
    assert(rights && !rights->test(0) && !rights->test(1) && rights->test(2));
    matches[2]=true;
    rights=tree->evaluate(matches);
    assert(rights && rights->count()==3);
    matches[0]=false;
    assert(tree->evaluate(matches)->none());
    auto bad=g;
    bad[0].declaration.includes=nested; // cycle
    assert(!C::compile(registered,rules,bad));
    bad=g;bad[1].declaration.includes=missing;
    assert(!C::compile(registered,rules,bad));
    bad=g;bad[1].name="$base";
    assert(!C::compile(registered,rules,bad));
    bad=g;bad[0].declaration.add=wildcard;
    assert(!C::compile(registered,rules,bad));
    const std::array<V,1> unknown{"unknown"},malformed{"cmd*"};
    auto r=rules;r[1].declaration.deny=unknown;
    assert(!C::compile(registered,r,g));
    r=rules;r[1].declaration.add=malformed;
    assert(!C::compile(registered,r,g));
    const std::array<V,4> ambiguous{"cmd.play","cmd.stop","admin.read","cmdother.read"};
    assert(!C::compile(ambiguous,rules,g));
    // Name can be reused in disjoint sibling scopes, not shadowed.
    const std::array<C::Group,2> siblings{{{1,"$local",{play,{},{}}},{2,"$local",{stop,{},{}}}}};
    const std::array<V,1> local{"$local"};
    const std::array<C::Rule,3> scoped{{
        {C::Tree::root_parent,{}},{0,{{},{},local}},{0,{{},{},local}}
    }};
    tree=C::compile(registered,scoped,siblings);
    assert(tree && tree->evaluate(std::array<bool,3>{true,true,false})->test(0));
    assert(!tree->evaluate(std::array<bool,3>{true,true,false})->test(1));
    std::cout<<"NATIVE_RIGHTS_COMPILER_PASS\n";
}
