// Licensed under the Open Software License v. 3.0.
#include "mssv/native_command_parser.h"
#include <cassert>
#include <iostream>
#include <utility>
using namespace mssv;
int main() {
    // Managed BotCommandTests.CommandParserTest vectors.
    const std::pair<std::u16string_view, std::u16string_view> cases[] = {
        {u"!aaa",u"aaa"}, {u"!a\"aa",u"a\"aa"}, {u"!aaa\"",u"aaa\""},
        {u"!a'aa",u"a'aa"}, {u"!aaa'",u"aaa'"}, {u"!\"aaa\"",u"aaa"},
        {u"!\"aaa",u"aaa"}, {u"!'aaa'",u"aaa"}, {u"!'aaa",u"aaa"},
        {u"!\"a\"aa\"",u"a"}, {u"!'a'aa'",u"a"},
        {u"!\"a'aa\"",u"a'aa"}, {u"!'a\"aa'",u"a\"aa"},
        {u"!\"a\\'aa\"",u"a\\'aa"}, {u"!\"a\\\"aa\"",u"a\"aa"},
        {u"!'a\\'aa'",u"a'aa"}, {u"!'a\\\"aa'",u"a\\\"aa"}
    };
    for (auto [input, expected] : cases) {
        auto ast = NativeCommandParser::parse(input);
        assert(ast && ast->root.kind == CommandAstKind::command);
        assert(!ast->root.parameters.empty());
        assert(ast->value(ast->root.parameters[0]) == expected);
    }
    auto plain = NativeCommandParser::parse(u"  text");
    assert(plain && plain->value(plain->root) == u"  text" && plain->tail(plain->root) == u"  text");
    auto empty = NativeCommandParser::parse(u"!");
    assert(empty && empty->root.parameters.empty());
    auto nested = NativeCommandParser::parse(u"!echo (!echo a b) c");
    assert(nested && nested->root.parameters.size() == 3);
    const auto& child = nested->root.parameters[1];
    assert(child.kind == CommandAstKind::command && child.parameters.size() == 3);
    assert(nested->value(child.parameters[1]) == u"a");
    assert(nested->tail(child.parameters[1]) == u"a b");
    assert(nested->tail(nested->root.parameters[2]) == u"c");
    auto quoted = NativeCommandParser::parse(u"!echo \"a b\" c");
    assert(quoted && quoted->root.parameters[1].position == 7);
    assert(quoted->root.parameters[1].length == 4 && quoted->tail(quoted->root.parameters[1]) == u"a b");
    auto unclosed = NativeCommandParser::parse(u"!echo (!echo a b");
    assert(unclosed && unclosed->root.parameters[1].parameters.size() == 3);
    auto stopped = NativeCommandParser::parse(u"!echo a) ignored");
    assert(stopped && stopped->root.parameters.size() == 2 && stopped->tail(stopped->root.parameters[1]) == u"a");
    auto leading = NativeCommandParser::parse(u"  !echo");
    assert(leading && leading->value(leading->root.parameters[0]) == u"!echo");
    auto unicode = NativeCommandParser::parse(u"!echo \U0001F600 x");
    assert(unicode && unicode->root.parameters[1].length == 2 && unicode->root.parameters[2].position == 9);
    auto custom = NativeCommandParser::parse(u"$cmd,a,b",u'$',u',');
    assert(custom && custom->root.parameters.size() == 3 && custom->value(custom->root.parameters[2]) == u"b");
    std::u16string deep = u"!";
    for (std::size_t i = 0; i < NativeCommandParser::max_depth; ++i) deep += u"(!";
    assert(!NativeCommandParser::parse(deep));
    std::u16string many = u"!";
    for (std::size_t i = 0; i < NativeCommandParser::max_nodes; ++i) many += u"a ";
    assert(!NativeCommandParser::parse(many));
    assert(!NativeCommandParser::parse(std::u16string(NativeCommandParser::max_input + 1,u'a')));
    std::cout << "NATIVE_COMMAND_PARSER_PASS\n";
}
