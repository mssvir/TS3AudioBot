// Licensed under the Open Software License v. 3.0.
#include "mssv/native_command_filter.h"
#include <array>
#include <cassert>
#include <iostream>
#include <utility>
using namespace mssv;
int main() {
    using V = std::u16string_view;
    const std::array<V,4> names{u"help",u"quit",u"play",u"ply"};
    for (auto [query,index] : std::array<std::pair<V,std::size_t>,5>{
        {{u"help",0},{u"y",3},{u"zorn",3},{u"q",1},{u"palyndrom",2}}}) {
        auto r = select_command_group(names, query, CommandFilter::ic3);
        assert(r.status == CommandSelectionStatus::selected && r.index == index);
    }
    const std::array<V,5> ambiguous{u"help",u"quit",u"play",u"ply",u"pla"};
    auto r=filter_commands(ambiguous,u"p",CommandFilter::ic3);
    assert(r && r->size()==2 && (*r)[0]==3 && (*r)[1]==4);
    assert(select_command_group(ambiguous,u"p",CommandFilter::ic3).status==CommandSelectionStatus::ambiguous);
    assert(select_command_group(names,u"",CommandFilter::ic3).status==CommandSelectionStatus::ambiguous);
    const std::array<V,2> group{u"",u"stop"};
    assert(select_command_group(group,u"",CommandFilter::ic3).index==0);
    const std::array<V,2> prefix{u"play",u"playlist"};
    assert(select_command_group(prefix,u"play",CommandFilter::substring).status==CommandSelectionStatus::selected);
    const std::array<V,2> reversed{u"playlist",u"play"};
    assert(select_command_group(reversed,u"play",CommandFilter::substring).status==CommandSelectionStatus::ambiguous);
    assert(select_command_group(names,u"PLAY",CommandFilter::exact).status==CommandSelectionStatus::ambiguous);
    assert(select_command_group(names,u"PLAY",CommandFilter::ic3).index==2);
    assert(select_command_group(names,u"play",CommandFilter::hamming).status==CommandSelectionStatus::unsupported);
    assert(select_command_group(names,u"\u00e9",CommandFilter::ic3).status==CommandSelectionStatus::unsupported);
    assert(select_command_group({},u"x",CommandFilter::ic3).status==CommandSelectionStatus::ambiguous);
    assert(command_filter_or_default("unknown")==CommandFilter::ic3);
    std::cout<<"NATIVE_COMMAND_FILTER_PASS\n";
}
