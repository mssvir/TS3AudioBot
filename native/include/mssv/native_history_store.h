// TS3AudioBot contributors. Licensed under OSL-3.0.
// Bounded durable history on the native document store, not LiteDB.
// Per-bot scope is selected by the trusted owner. No hidden file access.
#pragma once
#include "mssv/native_history.h"
#include "mssv/native_playlist_codec.h"
#include "mssv/native_db_store.h"
namespace mssv {
class NativeHistoryStore {
    NativeDbStore& db_;
    std::string scope_;
    std::size_t capacity_;
    static constexpr std::string_view collection="native-history-v1";
    static std::optional<std::int64_t> integer(const NativeJson* j){
        if(!j)return {};
        if(auto p=std::get_if<std::int64_t>(&j->value))return *p;
        if(auto p=std::get_if<std::uint64_t>(&j->value);p&&*p<=INT64_MAX)return static_cast<std::int64_t>(*p);
        return {};
    }
    static std::optional<NativeJson> encode(const NativeHistoryState& state){
        NativeJson::Array entries,deleted;
        for(const auto& e:state.snapshot()){
            auto r=native_audio_resource_json(e.resource);if(!r)return {};
            NativeJson uid;
            if(e.user_uid){
                auto s=native_utf16_to_utf8(*e.user_uid);if(!s||s->size()>128)return {};uid=NativeJson{std::move(*s)};
            }
            entries.push_back(NativeJson{NativeJson::Object{
                {"id",NativeJson{static_cast<std::int64_t>(e.id)}},
                {"legacy_user",e.legacy_user_invoke_id?NativeJson{static_cast<std::int64_t>(*e.legacy_user_invoke_id)}:NativeJson{}},
                {"uid",std::move(uid)},{"plays",NativeJson{static_cast<std::int64_t>(e.play_count)}},
                {"ticks",NativeJson{e.utc_ticks}},{"resource",std::move(*r)}}});
        }
        for(auto id:state.deleted_ids())deleted.push_back(NativeJson{static_cast<std::int64_t>(id)});
        return NativeJson{NativeJson::Object{{"format",NativeJson{std::int64_t{1}}},
            {"watermark",NativeJson{static_cast<std::int64_t>(state.allocation_high_watermark())}},
            {"deleted",NativeJson{std::move(deleted)}},{"entries",NativeJson{std::move(entries)}}}};
    }
    bool admitted()const noexcept{return capacity_>0&&capacity_<=4096&&native_config_io_detail::name_ok(scope_);}
    std::optional<NativeHistoryState> load()const{
        if(!db_.ready()||!admitted())return {};
        NativeHistoryState state(capacity_);
        auto row=db_.find(collection,scope_);
        if(!row)return state;
        auto version=integer(row->member("format")),watermark=integer(row->member("watermark"));
        auto e=row->member("entries"),d=row->member("deleted");
        if(version!=1||!watermark||*watermark<0||*watermark>INT32_MAX||!e||!d)return {};
        auto entries=std::get_if<NativeJson::Array>(&e->value),deleted=std::get_if<NativeJson::Array>(&d->value);
        if(!entries||!deleted||entries->size()>capacity_||deleted->size()>capacity_)return {};
        std::vector<NativeAudioLogEntry> decoded;std::vector<std::int32_t> free;
        decoded.reserve(entries->size());free.reserve(deleted->size());
        for(const auto& value:*entries){
            auto id=integer(value.member("id")),plays=integer(value.member("plays")),ticks=integer(value.member("ticks"));
            auto resource=value.member("resource"),uid=value.member("uid"),legacy=value.member("legacy_user");
            if(!id||*id<=0||*id>INT32_MAX||!plays||*plays<0||*plays>UINT32_MAX||!ticks||!resource||!uid||!legacy)return {};
            auto r=native_audio_resource_from_json(*resource);if(!r)return {};
            NativeAudioLogEntry entry{};entry.id=static_cast<std::int32_t>(*id);
            entry.resource=std::move(*r);entry.utc_ticks=*ticks;entry.play_count=static_cast<std::uint32_t>(*plays);
            if(!std::holds_alternative<std::nullptr_t>(uid->value)){
                auto text=std::get_if<std::string>(&uid->value);if(!text||text->size()>128)return {};
                auto decoded_uid=native_utf8_to_utf16(*text);if(!decoded_uid)return {};entry.user_uid=std::move(*decoded_uid);
            }
            if(!std::holds_alternative<std::nullptr_t>(legacy->value)){
                auto n=integer(legacy);if(!n||*n<0||*n>UINT32_MAX)return {};
                entry.legacy_user_invoke_id=static_cast<std::uint32_t>(*n);
            }
            decoded.push_back(std::move(entry));
        }
        for(const auto& value:*deleted){
            auto id=integer(&value);if(!id||*id<=0||*id>INT32_MAX)return {};free.push_back(static_cast<std::int32_t>(*id));
        }
        if(!state.restore(decoded)||!state.restore_allocator(static_cast<std::uint32_t>(*watermark),free))return {};
        return state;
    }
    NativeConfigIo save(std::uint64_t revision,const NativeHistoryState& state){
        auto row=encode(state);if(!row)return NativeConfigIo::invalid;
        const NativeDbStore::Mutation change{std::string(collection),scope_,std::move(row),false};
        return db_.commit(revision,std::span(&change,1));
    }
public:
    NativeHistoryStore(NativeDbStore& db,std::string scope,std::size_t capacity=4096)
        :db_(db),scope_(std::move(scope)),capacity_(capacity){}
    [[nodiscard]] std::optional<NativeHistoryState> snapshot()const{return load();}
    struct LogResult {NativeConfigIo status;std::optional<NativeAudioLogEntry> entry;};
    [[nodiscard]] LogResult log(const NativeHistorySaveData& data,std::int64_t now,bool fill_deleted){
        auto revision=db_.revision();auto state=load();if(!revision||!state)return {NativeConfigIo::invalid,{}};
        auto entry=state->log(data,now,u"anonymous",fill_deleted);
        if(!entry)return {NativeConfigIo::invalid,{}};
        auto status=save(*revision,*state);return {status,status==NativeConfigIo::ok?std::move(entry):std::nullopt};
    }
    [[nodiscard]] NativeConfigIo rename(std::uint32_t id,ResourceText title){
        auto revision=db_.revision();auto state=load();if(!revision||!state)return NativeConfigIo::invalid;
        if(!state->find_id(id))return NativeConfigIo::missing;
        if(!state->rename(id,std::move(title)))return NativeConfigIo::invalid;
        return save(*revision,*state);
    }
    [[nodiscard]] NativeConfigIo remove(std::uint32_t id){
        auto revision=db_.revision();auto state=load();if(!revision||!state)return NativeConfigIo::invalid;
        if(!state->remove(id))return NativeConfigIo::missing;
        return save(*revision,*state);
    }
};
}
