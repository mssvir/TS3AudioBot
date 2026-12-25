// TS3AudioBot - An advanced Musicbot for Teamspeak 3
// Copyright (C) 2017 TS3AudioBot contributors
// Port of Algorithm/IFilterAlgorithm.cs and CommandGroup selection.
// Licensed under the Open Software License v. 3.0.
#pragma once
#include <algorithm>
#include <cstddef>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

namespace mssv {
enum class CommandFilter { exact, substring, ic3, hamming };
enum class CommandSelectionStatus { selected, ambiguous, unsupported };
struct CommandSelection {
    CommandSelectionStatus status = CommandSelectionStatus::ambiguous;
    std::size_t index = 0;
};
[[nodiscard]] inline std::optional<CommandFilter> command_filter_by_name(std::string_view name) noexcept {
    if (name == "exact") return CommandFilter::exact;
    if (name == "substring") return CommandFilter::substring;
    if (name == "ic3") return CommandFilter::ic3;
    if (name == "hamming") return CommandFilter::hamming;
    return {};
}
[[nodiscard]] inline CommandFilter command_filter_or_default(std::string_view name) noexcept {
    return command_filter_by_name(name).value_or(CommandFilter::ic3);
}
// Registered built-in command namespace is ASCII lowercase/digits. Exact
// matching supports UTF-16; non-ASCII fuzzy/prefix inputs are explicitly
// unsupported until invariant case and culture-aware comparison are ported.
[[nodiscard]] inline std::optional<std::vector<std::size_t>> filter_commands(
    std::span<const std::u16string_view> names, std::u16string_view query, CommandFilter filter) {
    constexpr std::size_t max_names = 4096, max_name = 256;
    if (names.size() > max_names || query.size() > max_name || filter == CommandFilter::hamming) return {};
    auto ascii = [](std::u16string_view s) {
        return std::all_of(s.begin(), s.end(), [](char16_t c) { return c <= 127; });
    };
    for (auto name : names)
        if (name.size() > max_name || (filter != CommandFilter::exact && !ascii(name))) return {};
    if (filter != CommandFilter::exact && !ascii(query)) return {};
    std::vector<std::size_t> result;
    if (filter == CommandFilter::exact || filter == CommandFilter::substring) {
        for (std::size_t i = 0; i < names.size(); ++i) {
            if (filter == CommandFilter::exact ? names[i] == query : names[i].starts_with(query)) {
                result.push_back(i);
                // Managed SubstringFilter stops on an exact first result only.
                if (filter == CommandFilter::substring && result.size() == 1 && names[i] == query) break;
            }
        }
        return result;
    }
    if (filter != CommandFilter::ic3) return {};
    struct Candidate { std::size_t index, next; };
    std::vector<Candidate> candidates, next;
    candidates.reserve(names.size());
    next.reserve(names.size());
    for (std::size_t i = 0; i < names.size(); ++i) candidates.push_back({i, 0});
    auto lower = [](char16_t c) -> char16_t {
        return c >= u'A' && c <= u'Z' ? static_cast<char16_t>(c + (u'a' - u'A')) : c;
    };
    for (auto c : query) {
        next.clear();
        for (auto p : candidates) {
            auto name = names[p.index];
            for (auto pos = p.next; pos < name.size(); ++pos)
                if (lower(name[pos]) == lower(c)) { next.push_back({p.index, pos + 1}); break; }
        }
        if (!next.empty()) candidates.swap(next);
    }
    if (candidates.empty()) return result; // managed Min throws on empty; reject safely
    auto best = candidates.front();
    for (auto p : candidates)
        if (p.next < best.next || (p.next == best.next && names[p.index].size() < names[best.index].size()))
            best = p;
    for (auto p : candidates)
        if (p.next == best.next && names[p.index].size() == names[best.index].size()) result.push_back(p.index);
    return result;
}
// Does not execute a handler. The caller must enforce complexity and rights
// against the resolved registered command, not the user-supplied abbreviation.
[[nodiscard]] inline CommandSelection select_command_group(
    std::span<const std::u16string_view> names, std::u16string_view query, CommandFilter filter) {
    auto matches = filter_commands(names, query, filter);
    if (!matches) return {CommandSelectionStatus::unsupported, 0};
    if (matches->size() != 1 || (query.empty() && !names[matches->front()].empty()))
        return {CommandSelectionStatus::ambiguous, 0};
    return {CommandSelectionStatus::selected, matches->front()};
}
} // namespace mssv
