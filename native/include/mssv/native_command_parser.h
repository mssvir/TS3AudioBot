// TS3AudioBot - An advanced Musicbot for Teamspeak 3
// Copyright (C) 2017 TS3AudioBot contributors
// Port of CommandSystem/CommandParser.cs and Ast/{AstCommand,AstValue,AstNode}.cs.
// Licensed under the Open Software License v. 3.0.
#pragma once
#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <vector>
#include <utility>

namespace mssv {
// UTF-16 code units preserve managed Position/Length/TailLength semantics.
// The caller owns authorization, dispatch, command complexity and UTF-8 conversion.
// Parse success does not imply that a command is valid or authorized to execute.
enum class CommandAstKind { command, free_string, quoted_string };
struct CommandAstNode {
    CommandAstKind kind = CommandAstKind::command;
    std::size_t position = 0, length = 0, tail_length = 0;
    std::u16string quoted_value;
    std::vector<CommandAstNode> parameters;
};
struct CommandAst {
    std::u16string request;
    CommandAstNode root;
    [[nodiscard]] std::u16string_view value(const CommandAstNode& n) const noexcept {
        if (n.kind == CommandAstKind::quoted_string) return n.quoted_value;
        if (n.kind != CommandAstKind::free_string || n.position > request.size()) return {};
        return std::u16string_view(request).substr(n.position, n.length);
    }
    [[nodiscard]] std::u16string_view tail(const CommandAstNode& n) const noexcept {
        if (n.kind == CommandAstKind::quoted_string) return n.quoted_value;
        if (n.kind != CommandAstKind::free_string || n.position > request.size()) return {};
        return std::u16string_view(request).substr(n.position,
            n.tail_length == 0 ? std::u16string_view::npos : n.tail_length);
    }
};
class NativeCommandParser final {
public:
    static constexpr std::size_t max_input = 16384, max_depth = 64, max_nodes = 1024;
    [[nodiscard]] static std::optional<CommandAst> parse(
        std::u16string_view request, char16_t command = u'!', char16_t delimiter = u' ') {
        if (request.size() > max_input) return {};
        CommandAst result{std::u16string(request), {}};
        std::size_t start = 0;
        while (start < request.size() && is_whitespace(request[start])) ++start;
        if (start == request.size() || request[start] != command) {
            result.root.kind = CommandAstKind::free_string;
            result.root.length = request.size();
            return result;
        }
        NativeCommandParser parser(result.request, command, delimiter);
        if (!parser.parse_command(result.root, 1)) return {};
        return result;
    }
private:
    std::u16string_view input_;
    char16_t command_, delimiter_;
    std::size_t pos_ = 0, nodes_ = 0;
    NativeCommandParser(std::u16string_view input, char16_t command, char16_t delimiter)
        : input_(input), command_(command), delimiter_(delimiter) {}
    static constexpr bool is_whitespace(char16_t c) noexcept {
        return (c >= 0x0009 && c <= 0x000d) || c == 0x0020 || c == 0x0085 ||
            c == 0x00a0 || c == 0x1680 || (c >= 0x2000 && c <= 0x200a) ||
            c == 0x2028 || c == 0x2029 || c == 0x202f || c == 0x205f || c == 0x3000;
    }
    [[nodiscard]] bool nested() const noexcept {
        return pos_ + 1 < input_.size() && input_[pos_] == u'(' && input_[pos_ + 1] == command_;
    }
    [[nodiscard]] bool parse_command(CommandAstNode& node, std::size_t depth) {
        if (depth > max_depth || ++nodes_ > max_nodes) return false;
        // The managed parser only consumes the prefix at the current cursor,
        // despite using TrimStart for the initial command detection.
        if (pos_ < input_.size() && input_[pos_] == command_) ++pos_;
        while (pos_ < input_.size()) {
            while (pos_ < input_.size() && input_[pos_] == delimiter_) ++pos_;
            if (pos_ == input_.size()) break;
            if (input_[pos_] == u')') {
                for (auto& param : node.parameters)
                    if (param.kind != CommandAstKind::command)
                        param.tail_length = pos_ - param.position;
                ++pos_;
                return true; // root closing parenthesis also terminates managed parse
            }
            CommandAstNode param;
            if (nested()) {
                ++pos_;
                if (!parse_command(param, depth + 1)) return false;
            } else {
                if (++nodes_ > max_nodes) return false;
                const auto first = input_[pos_];
                if (first == u'"' || first == u'\'') {
                    param.kind = CommandAstKind::quoted_string;
                    param.position = ++pos_;
                    bool escaped = false;
                    while (pos_ < input_.size()) {
                        const auto c = input_[pos_++];
                        if (c == u'\\') {
                            escaped = true;
                        } else if (c == first) {
                            if (!escaped) break;
                            param.quoted_value.pop_back();
                            escaped = false;
                        } else {
                            escaped = false;
                        }
                        param.quoted_value.push_back(c);
                    }
                } else {
                    param.kind = CommandAstKind::free_string;
                    param.position = pos_;
                    while (pos_ < input_.size() && !nested() &&
                        input_[pos_] != u')' && input_[pos_] != delimiter_) ++pos_;
                    if (pos_ == param.position) return false;
                }
                param.length = pos_ - param.position;
            }
            node.parameters.push_back(std::move(param));
        }
        return true; // managed parser accepts unterminated quotes/commands
    }
};
} // namespace mssv
