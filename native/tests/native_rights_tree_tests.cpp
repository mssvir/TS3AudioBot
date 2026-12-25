#include "mssv/native_rights_tree.h"
#include <cassert>
#include <iostream>
using Tree=mssv::NativeRightsTree<8,8>;
int main(){
    using M=Tree::Mask;
    constexpr unsigned list=1,help=2,info=4,play=8,stop=16,extra=32;
    Tree tree;
    const M registered(list|help|info|play|stop|extra);
    const std::array<Tree::Rule,4> rules{{
        {Tree::root_parent,M(list|help),{},{}},
        {0,M(info),M(list),{}},
        {1,M(play),M(info),{}},
        {0,M(stop|help),M(help),M(list)}
    }};
    assert(tree.load(rules,registered));
    // Both branches match: union deepest leaf grants, including a sibling
    // grant that the other path denied. A child's deny suppresses parent.
    std::array<bool,4> match{true,true,true,true};
    assert(tree.evaluate(match)==M(list|help|play|stop));
    assert(!tree.permits(match,M(info)));
    assert(tree.permits(match,M(list|play)));
    // No child match means use parent; a nonmatching ancestor blocks even
    // a matching grandchild.
    match={true,false,true,false};
    assert(tree.evaluate(match)==M(list|help));
    match={true,true,false,false};
    assert(tree.evaluate(match)==M(help|info));
    match={true,true,true,false};
    assert(tree.evaluate(match)==M(help|play));
    match={false,true,true,true};
    assert(tree.evaluate(match)==M{});
    assert(!tree.permits(match,M(list))&&!tree.permits(match,M{}));
    assert(!tree.evaluate(std::span{match}.first(3)));
    assert(!tree.permits(match,M(128)));
    auto malformed=rules;malformed[2].parent=2;
    assert(!tree.load(malformed,registered)&&!tree.ready()&&!tree.evaluate(match));
    malformed=rules;malformed[3].add=M(128);
    assert(!tree.load(malformed,registered)&&!tree.ready());
    std::cout<<"NATIVE_RIGHTS_TREE_PASS\n";
}
