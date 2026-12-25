// Licensed under OSL-3.0. Concrete durable playlist/history commands.
// All calls run on the serialized bot owner. Resolution and decoder
// startup remain ticket-driven work owned by NativePlayManager's caller.
#pragma once
#include "mssv/native_playlist_store.h"
#include "mssv/native_history_store.h"
#include "mssv/native_play_manager.h"
#include "mssv/native_command_binding.h"
#include "mssv/native_command_extensions.h"
#include <cstdio>
namespace mssv {
namespace library_command_detail {
using R=NativeCommandResult;
using E=NativeCommandError;
using I=NativeConfigIo;
using Args=std::span<NativeLazyArgument>;
inline R fail(E e=E::command_error){return R::failure(e);}
inline R io(I s){
    if(s==I::ok)return {};
    if(s==I::uncertain||s==I::io_error)return fail(E::internal_error);
    return fail();
}
inline R outcome(NativePlayManager::Outcome s){return s==NativePlayManager::Outcome::accepted?R{}:fail();}
inline std::optional<NativeInvokerData> invoker(const NativeCommandContext& ctx){
    if(ctx.origin==NativeCommandContext::Origin::unspecified||!ctx.invoker_uid)return {};
    ts::catalog::Uid uid{*ctx.invoker_uid};
    if(!uid.valid()||uid.value=="serveradmin")return {};
    return NativeInvokerData{std::move(uid)};
}
inline std::optional<ResourceText> str(NativeLazyArgument& arg){
    auto r=native_command_to_string(arg.evaluate());auto t=r.text();
    if(!t||t->size()>16384)return {};
    return ResourceText(*t);
}
inline std::optional<std::string> id(NativeLazyArgument& arg){
    auto s=str(arg);return s?native_utf16_to_utf8(*s):std::nullopt;
}
template<class T>inline std::optional<T> number(NativeLazyArgument& arg){
    auto r=arg.evaluate();return native_bind::integer<T>(r);
}
inline std::optional<NativeJson> json_text(std::u16string_view text){
    return native_playlist_codec_detail::json_text(text);
}
inline R result(NativeJson raw,ResourceText display){
    if(display.size()>65536||!NativeJsonWriter::serialize(raw))return fail(E::no_return_match);
    return {NativeStructuredResult{std::move(raw),std::move(display)},{}};
}
inline std::optional<std::string> utc_timestamp(std::int64_t ticks){
    if(ticks<0||ticks>3155378975999999999LL)return {};
    using namespace std::chrono;
    constexpr auto epoch=sys_days{year{1}/January/1};
    auto date=epoch+days{ticks/864000000000LL};
    year_month_day ymd(date);
    auto rest=ticks%864000000000LL;
    auto sec=rest/10000000;
    char buffer[40]{};
    auto n=std::snprintf(buffer,sizeof buffer,"%04d-%02u-%02uT%02d:%02d:%02d.%07d",
        int(ymd.year()),unsigned(ymd.month()),unsigned(ymd.day()),
        int(sec/3600),int(sec/60%60),int(sec%60),int(rest%10000000));
    if(n<=0||static_cast<std::size_t>(n)>=sizeof buffer)return {};
    std::string out(buffer,static_cast<std::size_t>(n));
    while(out.back()=='0')out.pop_back();
    if(out.back()=='.')out.pop_back();
    out+='Z';return out;
}
inline std::optional<NativeJson> log_row(const NativeAudioLogEntry& e){
    auto resource=native_audio_resource_json(e.resource);if(!resource)return {};
    NativeJson uid;
    if(e.user_uid){auto s=json_text(*e.user_uid);if(!s)return {};uid=std::move(*s);}
    auto timestamp=utc_timestamp(e.utc_ticks);if(!timestamp)return {};
    return NativeJson{NativeJson::Object{{"Id",NativeJson{static_cast<std::int64_t>(e.id)}},
        {"AudioResource",std::move(*resource)},{"UserUid",std::move(uid)},
        {"UserInvokeId",e.legacy_user_invoke_id?NativeJson{static_cast<std::uint64_t>(*e.legacy_user_invoke_id)}:NativeJson{}},
        {"PlayCount",NativeJson{static_cast<std::int64_t>(e.play_count)}},{"Timestamp",NativeJson{std::move(*timestamp)}}}};
}
inline R history_rows(std::span<const NativeAudioLogEntry> rows){
    NativeJson::Array raw;ResourceText display;
    for(const auto& e:rows){
        auto row=log_row(e);auto n=native_utf8_to_utf16(std::to_string(e.id));if(!row||!n)return fail();
        raw.push_back(std::move(*row));
        display+=*n+u": "+e.resource.title.value_or(e.resource.resource_id)+u"\n";
        if(display.size()>65536)return fail();
    }
    return result(NativeJson{std::move(raw)},std::move(display));
}
}
inline bool native_register_library_commands(NativeCommandDispatcher& d,NativePlaylistStore& store,
    NativePlaylistManager& queue,NativeHistoryStore& history,NativePlayManager& play,
    std::function<ResourceText(std::u16string_view)> lower,
    std::function<std::optional<ResourceText>(const NativeAudioResource&)> restore_link={}){
    using namespace library_command_detail;
    if(!lower)return false;
    auto read_list=[&](std::string_view id)->NativePlaylistStore::Read{
        if(id==".mix")return {I::ok,queue.current_list()};
        return store.read(id);
    };
    if(!d.register_handler(u"list create",[&store](auto&,Args a)->R{
        if(a.empty()||a.size()>2)return fail(E::missing_parameter);
        auto name=id(a[0]);auto title=a.size()==2?str(a[1]):str(a[0]);
        return name&&title?io(store.create(*name,*title)):fail();
    }))return false;
    if(!d.register_handler(u"list clear",[&store,&queue](auto&,Args a)->R{
        if(a.size()!=1)return fail(E::missing_parameter);
        auto name=id(a[0]);if(!name)return fail();
        if(*name==".mix"){queue.clear();return {};}
        return io(store.edit(*name,[](auto& list){list.clear();return I::ok;}));
    }))return false;
    if(!d.register_handler(u"list name",[&store](auto&,Args a)->R{
        if(a.size()!=2)return fail(E::missing_parameter);
        auto name=id(a[0]);auto title=str(a[1]);if(!name||!title)return fail();
        return io(store.edit(*name,[&](auto& list){list.set_title(*title);return I::ok;}));
    }))return false;
    if(!d.register_handler(u"list merge",[&store](auto&,Args a)->R{
        if(a.size()!=2)return fail(E::missing_parameter);
        auto name=id(a[0]),source=id(a[1]);return name&&source?io(store.merge(*name,*source)):fail();
    }))return false;
    if(!d.register_handler(u"list delete",[&store](auto& ctx,Args a)->R{
        if(a.size()!=1)return fail(E::missing_parameter);
        // Managed chat path needs an explicit confirmation session; not
        // implemented here. Never execute chat deletion without confirmation.
        if(ctx.origin!=NativeCommandContext::Origin::api)return fail(E::missing_context);
        auto name=id(a[0]);return name?io(store.erase(*name)):fail();
    }))return false;
    if(!d.register_handler(u"list item move",[&store](auto&,Args a)->R{
        if(a.size()!=3)return fail(E::missing_parameter);
        auto name=id(a[0]);auto from=number<std::uint32_t>(a[1]),to=number<std::uint32_t>(a[2]);
        if(!name||!from||!to)return fail();
        return io(store.edit(*name,[&](auto& list){return list.move_item(*from,*to)==PlaylistEdit::ok?I::ok:I::invalid;}));
    }))return false;
    if(!d.register_handler(u"list item delete",[&store](auto&,Args a)->R{
        if(a.size()!=2)return fail(E::missing_parameter);
        auto name=id(a[0]);auto index=number<std::uint32_t>(a[1]);if(!name||!index)return fail();
        return io(store.edit(*name,[&](auto& list){return list.remove_at(*index)==PlaylistEdit::ok?I::ok:I::invalid;}));
    }))return false;
    if(!d.register_handler(u"list item name",[&store](auto&,Args a)->R{
        if(a.size()!=3)return fail(E::missing_parameter);
        auto name=id(a[0]);auto index=number<std::uint32_t>(a[1]);auto title=str(a[2]);
        if(!name||!index||!title)return fail();
        return io(store.edit(*name,[&](auto& list){return list.rename_item(*index,*title)==PlaylistEdit::ok?I::ok:I::invalid;}));
    }))return false;
    if(!d.register_handler(u"list list",[&store](auto&,Args a)->R{
        if(a.size()>1)return fail();
        auto pattern=a.empty()?std::optional<std::string>(""):id(a[0]);if(!pattern)return fail();
        auto lists=store.list(*pattern);if(!lists)return fail();
        NativeJson::Array raw;ResourceText display;
        for(const auto& list:*lists){
            auto name=json_text(list.id),title=json_text(list.title);if(!name||!title)return fail();
            raw.push_back(NativeJson{NativeJson::Object{{"Id",std::move(*name)},{"Title",std::move(*title)},
                {"SongCount",NativeJson{static_cast<std::uint64_t>(list.song_count)}},{"DisplayOffset",NativeJson{std::int64_t{0}}}}});
            if(!display.empty())display+=u", ";
            display+=list.id;
        }
        return result(NativeJson{std::move(raw)},std::move(display));
    }))return false;
    if(!d.register_handler(u"list show",[read_list,restore_link](auto&,Args a)->R{
        if(a.empty()||a.size()>3)return fail(E::missing_parameter);
        auto name=id(a[0]);if(!name)return fail();
        auto list=read_list(*name);if(!list.list)return io(list.status);
        auto offset=a.size()>1?number<std::int32_t>(a[1]):std::optional<std::int32_t>(0);
        auto count=a.size()>2?number<std::int32_t>(a[2]):std::optional<std::int32_t>(20);
        if(!offset||!count)return fail();
        auto start=static_cast<std::size_t>(std::clamp(*offset,0,static_cast<int>(list.list->size())));
        auto length=static_cast<std::size_t>(std::clamp(*count,0,static_cast<int>(std::min<std::size_t>(20,list.list->size()-start))));
        NativeJson::Array items;ResourceText display=list.list->title()+u"\n";
        for(std::size_t i=start;i<start+length;++i){
            auto& item=list.list->at(i);
            // The owner supplies a metadata-only link restorer. Never use
            // an untrusted resource ID as a guessed public URL.
            auto type=json_text(item.resource.audio_type);
            auto title=item.resource.title?json_text(*item.resource.title):std::optional<NativeJson>(NativeJson{});
            auto link=restore_link?restore_link(item.resource):std::nullopt;
            auto link_json=link?json_text(*link):std::optional<NativeJson>(NativeJson{});
            auto n=native_utf8_to_utf16(std::to_string(i));
            if(!type||!title||!link_json||!n)return fail();
            items.push_back(NativeJson{NativeJson::Object{{"AudioType",std::move(*type)},
                {"Title",std::move(*title)},{"Link",std::move(*link_json)}}});display+=*n+u": "+item.describe()+u"\n";
            if(display.size()>65536)return fail();
        }
        auto title=json_text(list.list->title());if(!title)return fail();
        return result(NativeJson{NativeJson::Object{{"Id",NativeJson{*name}},{"Title",std::move(*title)},
            {"SongCount",NativeJson{static_cast<std::uint64_t>(list.list->size())}},
            {"DisplayOffset",NativeJson{static_cast<std::uint64_t>(start)}},{"Items",NativeJson{std::move(items)}}}},std::move(display));
    }))return false;
    for(bool enqueue:{false,true}){
        if(!d.register_handler(enqueue?u"list queue":u"list play",[read_list,&play,enqueue](auto& ctx,Args a)->R{
            if(a.empty()||a.size()>(enqueue?1u:2u))return fail(E::missing_parameter);
            auto who=invoker(ctx);auto name=id(a[0]);if(!who||!name)return fail(E::missing_context);
            auto list=read_list(*name);if(!list.list)return io(list.status);
            auto index=a.size()==2?number<std::uint32_t>(a[1]):std::optional<std::uint32_t>(0);
            if(!index||*index>=list.list->size())return fail();
            return outcome(enqueue?play.enqueue(*who,list.list->items()):play.play_items(*who,list.list->items(),*index));
        }))return false;
    }
    for(bool enqueue:{false,true}){
        if(!d.register_handler(enqueue?u"history add":u"history play",[&history,&play,enqueue](auto& ctx,Args a)->R{
            if(a.size()!=1)return fail(E::missing_parameter);
            auto who=invoker(ctx);auto id=number<std::uint32_t>(a[0]);if(!who||!id)return fail();
            auto state=history.snapshot();if(!state)return fail(E::internal_error);
            auto row=state->find_id(*id);if(!row)return fail();
            NativePlaylistItem item{row->resource,{}};
            return outcome(enqueue?play.enqueue(*who,std::span(&item,1)):play.play_items(*who,std::span(&item,1)));
        }))return false;
    }
    if(!d.register_handler(u"history rename",[&history](auto&,Args a)->R{
        if(a.size()!=2)return fail(E::missing_parameter);
        auto id=number<std::uint32_t>(a[0]);auto title=str(a[1]);return id&&title?io(history.rename(*id,std::move(*title))):fail();
    }))return false;
    if(!d.register_handler(u"history delete",[&history](auto& ctx,Args a)->R{
        if(a.size()!=1)return fail(E::missing_parameter);
        if(ctx.origin!=NativeCommandContext::Origin::api)return fail(E::missing_context);
        auto id=number<std::uint32_t>(a[0]);return id?io(history.remove(*id)):fail();
    }))return false;
    for(auto path:{u"history id",u"history from",u"history title",u"history last"}){
        if(!d.register_handler(path,[&history,&play,lower,path=std::u16string_view(path)](auto& ctx,Args a)->R{
            auto state=history.snapshot();if(!state)return fail(E::internal_error);
            if(path==u"history id"){
                if(a.size()!=1)return fail(E::missing_parameter);
                auto value=str(a[0]);if(!value)return fail();
                if(*value==u"last"||*value==u"next"){
                    auto id=static_cast<std::int64_t>(state->highest_id())+(*value==u"next"?1:0);
                    return {id,{}};
                }
                auto id=native_bind::integer<std::uint32_t>(std::u16string_view(*value));auto row=id?state->find_id(*id):nullptr;
                if(!row)return fail();
                auto raw=log_row(*row);if(!raw)return fail();
                auto text=native_utf8_to_utf16(std::to_string(row->id));if(!text)return fail();
                return result(std::move(*raw),*text+u": "+row->resource.title.value_or(row->resource.resource_id));
            }
            NativeHistorySearchQuery query;
            if(path==u"history last"&&a.empty()){
                auto who=invoker(ctx);if(!who)return fail(E::missing_context);
                query.max_results=1;auto rows=state->search(query,lower);
                if(rows.empty())return fail();
                NativePlaylistItem item{rows.front().resource,{}};
                return outcome(play.play_items(*who,std::span(&item,1)));
            }
            std::size_t count_at=0;
            if(path!=u"history last"){
                if(a.empty())return fail(E::missing_parameter);
                auto s=str(a[0]);if(!s)return fail();
                if(path==u"history from")query.user_uid=std::move(*s);
                else query.title_part=std::move(*s);
                count_at=1;
            }
            if(a.size()>count_at+1)return fail();
            if(a.size()>count_at){
                auto n=number<std::int32_t>(a[count_at]);if(!n||*n<0||*n>100)return fail();
                query.max_results=*n;
            }
            auto rows=state->search(query,lower);return history_rows(rows);
        }))return false;
    }
    for(auto path:{u"next",u"previous",u"jump"}){
        if(!d.register_handler(path,[&play,&queue,path=std::u16string_view(path)](auto& ctx,Args a)->R{
            auto who=invoker(ctx);if(!who)return fail(E::missing_context);
            if(path!=u"jump"){
                if(!a.empty())return fail();
                return outcome(play.move(*who,path==u"next"?PlaylistMove::next:PlaylistMove::previous));
            }
            if(a.size()!=1)return fail(E::missing_parameter);
            auto text=str(a[0]);if(!text)return fail();
            std::int64_t index;
            if(text->starts_with(u"@")){
                auto tail=native_bind::trim(std::u16string_view(*text).substr(1));
                auto relative=tail.empty()?std::optional<std::int32_t>(0):native_bind::integer<std::int32_t>(tail);
                if(!relative)return fail();
                index=static_cast<std::int64_t>(queue.index())+*relative;
            }else{
                auto absolute=native_bind::integer<std::int32_t>(std::u16string_view(*text));if(!absolute)return fail();index=*absolute;
            }
            if(index<0||index>INT32_MAX)return fail();
            return outcome(play.jump(*who,static_cast<std::int32_t>(index)));
        }))return false;
    }
    return true;
}
}
