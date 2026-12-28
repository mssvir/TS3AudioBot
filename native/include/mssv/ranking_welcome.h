// KBTS3AudioBot contributors. Licensed under OSL-3.0.
// Historical welcome message composition. No event registration or sending.
#pragma once
#include "mssv/ranking_policy.h"
namespace mssv::ranking {
struct WelcomeMessage {ClientId target;Uid uid;std::string text,poke;};
inline std::optional<WelcomeMessage> welcome_message(std::span<const RankingClient> rows,
    ClientId joined,ServerGroupId bot,ServerGroupId fresh,ServerGroupId level_one) {
    if(!joined.value||!bot.value||!fresh.value||!level_one.value||fresh==bot||
       level_one==bot||!valid_ranking_snapshot(rows))return {};
    const RankingClient* target=nullptr;
    for(const auto& c:rows)if(c.id==joined)target=&c;
    if(!target||!target->full||has_group(*target,bot)||
       (!has_group(*target,fresh)&&!has_group(*target,level_one)))return {};
    std::string list;
    for(const auto& c:rows) {
        if(c.id==joined||!c.full||has_group(c,bot))continue;
        std::string safe;
        for(char ch:c.name) {
            if(ch=='[')safe+="［";
            else if(ch==']')safe+="］";
            else if(static_cast<unsigned char>(ch)<32||ch==127)safe+=' ';
            else safe+=ch;
        }
        if(list.size()+safe.size()+4>6000)return {};
        list+=" - "+safe+"\n";
    }
    std::string text=R"MSG(
Willkommen auf [b][color=#24336b]K[/color][color=#0095db]B[/color][/b] - [color=#24336b]Teamspeak[/color][color=#0095db]Server[/color].
Hier wird gezockt, diskutiert und viel gelacht. Da wir in letzter Zeit oft Besuch von Trolls bekommen die sehr laut irgendwelche
sound Dateien abspielen, sind wir gezwungen alle neuen Benutzer erstmal genau unter die Lupe zu nehmen. Schreib dazu einfach Jemand an.

[b][color=red]Um in einer der Kanäle zu gelangen musst du jemand der Online ist anschreiben.[/color][/b]
Momentan Online:
)MSG";
    text+=list;
    text+=R"MSG(

[URL=https://klabausterbeere.xyz]Home[/URL] | [URL=https://klabausterbeere.xyz/ts-viewer/]TS-Viewer[/URL] | [URL=https://klabausterbeere.xyz/ts-invites/#regeln]Regeln[/URL] | [URL=https://sinusbot.klabausterbeere.xyz/]Sinusbot GUI[/URL] | [URL=https://klabausterbeere.xyz/kb-chat-free/]KB-Chat[/URL] | [URL=https://meet.klabausterbeere.xyz/]KB-Meet[/URL]

[b]SHARE LINK: [URL]https://klabausterbeere.xyz/ts-invites[/URL][/b]

!!! WICHTIG !!!! Hallo Frischling, bitte sieh dir die Nachricht im Chatfenter an!)MSG";
    if(text.size()>8192)return {};
    return WelcomeMessage{target->id,target->uid,std::move(text),
        "Hallo Frischling, bitte sieh dir die Nachricht im Chatfenter an!"};
}
} // namespace mssv::ranking
