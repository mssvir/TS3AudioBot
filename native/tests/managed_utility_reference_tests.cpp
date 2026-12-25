// Licensed under OSL-3.0. Native translations of managed unit fixtures.
#include "mssv/native_span_io.h"
#include "mssv/native_ring_queue.h"
#include "mssv/native_util.h"
#include "mssv/playlist_listed_shuffle.h"
#include "mssv/playlist_shuffle.h"
#include "mssv/playlist_cursor.h"
#include "mssv/native_text_format.h"
#include <cassert>
#include <array>
using namespace mssv;
void span_cases(){
    constexpr std::string_view input="one,,three,";
    NativeSpanSplitter<char> s(std::span<const char>(input.data(),input.size()),',');
    std::span<const char> first;
    {auto temporary=s.next();assert(temporary);first=*temporary;}
    assert(std::string_view(first.data(),first.size())=="one");
    auto empty=s.next();assert(empty&&empty->empty());
    auto third=s.next();assert(third&&std::string_view(third->data(),third->size())=="three");
    auto trailing=s.next();assert(trailing&&trailing->empty()&&!s.next());
    assert(std::string_view(first.data(),first.size())=="one");
    constexpr std::string_view single="single";
    NativeSpanSplitter<char> one(std::span<const char>(single.data(),single.size()),',');
    auto only=one.next();assert(only&&std::string_view(only->data(),only->size())==single&&!one.next());
}
void ring_cases(){
    using ts::RingQueue;using ts::ItemSetStatus;
    RingQueue<int> q(3,5);
    assert(q.set(0,42)&&q.peek(0)&&*q.peek(0)==42);
    assert(q.set(1,43)&&!q.set(1,99)&&*q.peek(1)==43);
    assert(q.dequeue()==42&&*q.peek(0)==43&&!q.peek(1));
    assert(q.set(3,45)&&q.set(2,44)&&!q.set(4,99));
    assert(q.dequeue()==43&&q.dequeue()==44&&q.set(4,46)&&!q.set(5,99)&&q.set(0,47));
    assert(q.dequeue()==45&&q.dequeue()==46&&q.dequeue()==47);
    assert(q.set(2,49)&&!q.dequeue()&&q.set(1,48));
    assert(q.dequeue()==48&&q.dequeue()==49);
    RingQueue<int> wrap(50,65536);
    for(int i=0;i<65525;++i){assert(wrap.set(i,i));assert(wrap.dequeue()==i);}
    assert(wrap.is_set(65515)==ItemSetStatus::outside_set);
    for(int i=65525;i<65545;++i)assert(wrap.set(i%65536,42));
    for(int i=0;i<20;++i)assert(wrap.dequeue()==42);
    assert(wrap.window().generation()==1);
    RingQueue<int> blocks(100,65536);
    unsigned id=0;
    for(int n=1;n<100;++n){
        for(int i=0;i<n;++i)assert(blocks.set(id++,i));
        for(int i=0;i<n;++i)assert(blocks.dequeue()==i);
        RingQueue<int> fresh(100,65536);
        for(int i=0;i<n;++i)assert(fresh.set(i,i));
        for(int i=0;i<n;++i)assert(fresh.dequeue()==i);
    }
}
void shuffle_cases(){
    // Same 1..999 lengths, both traversal directions as managed fixture.
    for(int n=1;n<1000;++n)for(bool forward:{false,true}){
        PlaylistCursor normal;
        ListedShuffle listed;
        PlaylistShuffle lfsr;
        assert(listed.set_length(n)&&lfsr.set_length(n));
        listed.set_seed(n);lfsr.set_seed(n);
        std::vector<bool> a(n),b(n),c(n);
        for(int i=0;i<n;++i){
            auto index=normal.move(n,PlaylistLoop::all,forward?PlaylistMove::next:PlaylistMove::previous,true);
            assert(index&&*index>=0&&*index<n&&!a[*index]);a[*index]=true;
            (void)listed.step(forward);auto j=listed.index();
            assert(j>=0&&j<n&&!b[j]);b[j]=true;
            assert(lfsr.step(forward).has_value());auto k=lfsr.index();
            assert(k>=0&&k<n&&!c[k]);c[k]=true;
        }
    }
}
void seed_cases(){
    for(int i=0;i<100000;++i){
        auto seed=native_seed_text(i);
        assert(std::all_of(seed.begin(),seed.end(),[](char c){return c>='a'&&c<='z';}));
        assert(native_text_seed(std::u16string(seed.begin(),seed.end()))==i);
    }
}
void split_cases(){
    const std::string text=R"MSSV(Playlist: "[B]asdf2[/B]" with 110 songs.
0: 【nami】 One of Repetition -「繰り返し一粒 」を歌ってみた
1: God knows... ''The Melancholy of Haruhi Suzumiya'' 【涼宮ハルヒの憂鬱】Kadokawa公認MAD【ﾍﾞｰｽ 演奏】
2: Noucome op Full
3: 麻枝 准×やなぎなぎ「無敵のSoldier」
4: Nisemonogatari Opening 3 - Platinum Disco (Yuka Iguchi) HD
5: SAO II OP   Courage Full
6: SAO II OP Ignite Full
7: 「Secret base～君がくれたもの～」cover by【Mesｘmokonaｘ冥月ｘ洛】
8: [HQ] Yousei Teikoku - Kokou no Sousei
9: Yousei Teikoku - Kikai Shoujo Gensou
10: Yousei Teikoku-  Tasogare no Gekka
11: Yousei Teikoku - Wahrheit
12: 【Karaoke】IA IA ★ Night of Desire【on vocal】 samfree
13: [1080P Full風] Luka Luka★Night Fever ルカルカ★ナイトフィーバー 巡音ルカ Project DIVA English lyrics romaji subtitles
14: Vocaloid - Nekomura Iroha - Cat Cat ☆Super Fever Night
15: [Piko] "Piko Piko ☆Legend Of The Night " english subbed [english / romaji in the description]
16: 【MMD】 Pomp And Circumstance 【Yukari & Lily】
17: 【MMD】 Two Faced Lovers (Nikoman Ver.) 【CUL】
18: 【CUL】「Aokigahara -青木ヶ原-」【Vocaloidカバー】
19: 【MMD】 LUVORATORRRRRY! 【Kagamine Rin & GUMI】
)MSSV";
    for(std::size_t n=4;n<8192;++n){
        auto parts=native_split_text(text,NativeLongTextBehaviour::split_hard,n);
        assert(parts);
        std::string joined;
        for(const auto& part:*parts){
            auto cost=native_ts_token_length(part);assert(cost&&*cost<=n);
            joined+=part;
        }
        assert(joined==text);
    }
    assert(!native_split_text(text,NativeLongTextBehaviour::split_hard,3));
}
void color_cases(){
    using F=NativeTextFlag;
    const auto bold=NativeTextMod{}.with(F::bold);
    const auto italic=bold.with(F::italic),underline=NativeTextMod{}.with(F::underline);
    const auto red=NativeTextColor{255,0,0,false},blue=NativeTextColor{0,0,255,false},
        orange=NativeTextColor{255,128,0,false},dark=NativeTextColor{0,0,1,false},
        coral=NativeTextColor{255,17,17,false};
    // Intentional native balanced-tag output, rather than the old
    // unclosed or crossing tags. Preserve the same styles and RGB values.
    auto check=[](NativeAppliedTextMod format,std::vector<NativeAppliedTextMod> args,std::string_view expected){
        NativeTextModBuilder b;assert(b.append_format(format,args));assert(b.finish()==expected);
    };
    check({"Hello {0}",bold.with_color(red)},{{"World",bold}},
        "[B][COLOR=red]Hello [/COLOR]World[/B]");
    check({"Hello {0}",bold.with_color(blue)},{{"World",italic}},
        "[B][COLOR=#00F]Hello [/COLOR][I]World[/I][/B]");
    check({"Hello {0}{1}",bold.with_color(orange)},{{"World",italic},{", How are you?",underline}},
        "[B][COLOR=#FF8000]Hello [/COLOR][I]World[/I][/B][U], How are you?[/U]");
    check({"Hello {0} but {1}",bold.with_color(dark)},{{"World",italic},{", How are you?",underline}},
        "[B][COLOR=#000001]Hello [/COLOR][I]World[/I][COLOR=#000001] but [/COLOR][/B][U], How are you?[/U]");
    check({"Hello {0} but {1}",bold.with_color(coral)},{{"World",italic.with(F::strike)},{", How are you?",underline}},
        "[B][COLOR=#F11]Hello [/COLOR][I][S]World[/S][/I][COLOR=#F11] but [/COLOR][/B][U], How are you?[/U]");
    check({"Hello {0} but {1}",{}},{{"World",bold.with_color(red)},{", How are you?",bold.with_color(red)}},
        "Hello [B][COLOR=red]World[/COLOR][/B] but [B][COLOR=red], How are you?[/COLOR][/B]");
    check({"Hello {0} but {1}",NativeTextMod{}.with_color(red)},{{"World",NativeTextMod{}.with_color(blue)},{", How are you?",NativeTextMod{}.with_color(blue)}},
        "[COLOR=red]Hello [/COLOR][COLOR=#00F]World[/COLOR][COLOR=red] but [/COLOR][COLOR=#00F], How are you?[/COLOR]");
}
int main(){span_cases();ring_cases();shuffle_cases();seed_cases();split_cases();color_cases();}
