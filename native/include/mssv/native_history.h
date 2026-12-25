// TS3AudioBot - An advanced Musicbot for Teamspeak 3
// Copyright (C) 2017 TS3AudioBot contributors
// Port of History/{AudioLogEntry,HistorySaveData,SearchQuery,HistoryManager}.cs.
// Licensed under the Open Software License v. 3.0.
#pragma once
#include "mssv/native_resource_playlist.h"
#include <algorithm>
#include <cstdint>
#include <deque>
#include <limits>
#include <map>
#include <optional>
#include <span>
#include <set>
#include <string_view>
#include <utility>
#include <vector>

namespace mssv {
struct NativeAudioLogEntry {
    std::int32_t id=0;
    std::optional<std::uint32_t> legacy_user_invoke_id;
    std::optional<ResourceText> user_uid;
    std::uint32_t play_count=0;
    std::int64_t utc_ticks=0;
    NativeAudioResource resource;
};
struct NativeHistorySaveData {
    NativeAudioResource resource;
    std::optional<ResourceText> invoker_uid;
};
struct NativeHistorySearchQuery {
    std::optional<ResourceText> title_part,user_uid;
    std::optional<std::int64_t> last_invoked_after_ticks;
    std::int32_t max_results=10;
};
// Storage-independent history state. A future durable transaction owner must
// persist the replacement state before publishing it; no DB access here.
class NativeHistoryState {
public:
    explicit NativeHistoryState(std::size_t capacity):capacity_(capacity){}
    [[nodiscard]] std::size_t size()const noexcept{return entries_.size();}
    [[nodiscard]] std::uint32_t highest_id()const noexcept{
        return entries_.empty()?0:static_cast<std::uint32_t>(entries_.rbegin()->first);
    }
    // Restore explicit IDs, legacy invoker IDs and timestamps from an
    // admitted snapshot. Reject duplicate identity or ambiguous legacy keys.
    // The managed unused-ID queue is not restored from the legacy database.
    [[nodiscard]] bool restore(std::span<const NativeAudioLogEntry> source){
        if(source.size()>capacity_)return false;
        NativeHistoryState next(capacity_);
        for(const auto& item:source){
            if(item.id<=0||!valid_ticks(item.utc_ticks)||next.entries_.contains(item.id))return false;
            auto key=item.resource.legacy_unique_id();
            if(!next.keys_.emplace(std::move(key),item.id).second)return false;
            next.entries_.emplace(item.id,item);
        }
        next.high_watermark_=next.highest_id();
        entries_.swap(next.entries_);keys_.swap(next.keys_);
        unused_.clear();high_watermark_=next.high_watermark_;
        return true;
    }
    [[nodiscard]] const NativeAudioLogEntry* find_id(std::uint32_t id)const noexcept{
        if(id>static_cast<std::uint32_t>(std::numeric_limits<std::int32_t>::max()))return nullptr;
        auto it=entries_.find(static_cast<std::int32_t>(id));
        return it==entries_.end()?nullptr:&it->second;
    }
    [[nodiscard]] const NativeAudioLogEntry* find_resource(const NativeAudioResource& resource)const{
        auto it=keys_.find(resource.legacy_unique_id());
        if(it==keys_.end())return nullptr;
        auto* entry=find_id(static_cast<std::uint32_t>(it->second));
        return entry&&entry->resource==resource?entry:nullptr;
    }
    [[nodiscard]] std::optional<NativeAudioLogEntry> log(const NativeHistorySaveData& data,
        std::int64_t now_ticks,std::u16string_view anonymous_uid,bool fill_deleted_ids){
        if(!valid_ticks(now_ticks))return {};
        auto key=data.resource.legacy_unique_id();
        auto found=keys_.find(key);
        if(found!=keys_.end()){
            auto& current=entries_.at(found->second);
            if(!(current.resource==data.resource)||current.play_count==std::numeric_limits<std::uint32_t>::max())return {};
            // Preserve first invoker and metadata, updating only count/time.
            auto updated=current;
            updated.utc_ticks=now_ticks;++updated.play_count;
            current=updated;return updated;
        }
        if(size()>=capacity_||!data.resource.title||blank(*data.resource.title))return {};
        const bool reuse=fill_deleted_ids&&!unused_.empty();
        if(!reuse&&high_watermark_>=static_cast<std::uint32_t>(std::numeric_limits<std::int32_t>::max()))return {};
        auto id=reuse?unused_.front():static_cast<std::int32_t>(high_watermark_+1);
        NativeAudioLogEntry item{id,{},data.invoker_uid?data.invoker_uid:std::optional<ResourceText>(anonymous_uid),
            1,now_ticks,data.resource};
        auto [it,inserted]=entries_.emplace(id,item);
        if(!inserted)return {};
        try {
            if(!keys_.emplace(std::move(key),id).second){entries_.erase(it);return {};}
        }catch(...){entries_.erase(it);throw;}
        if(reuse)unused_.pop_front();
        else high_watermark_=static_cast<std::uint32_t>(id);
        return item;
    }
    [[nodiscard]] bool remove(std::uint32_t id){
        const auto* entry=find_id(id);
        if(!entry)return false;
        auto key=entry->resource.legacy_unique_id();
        auto signed_id=entry->id;
        // Reuse is explicit, never reconstruct deleted IDs by inference.
        // Bound memory if a caller repeatedly deletes without enabling reuse.
        if(unused_.size()<capacity_)unused_.push_back(signed_id);
        keys_.erase(key);entries_.erase(signed_id);return true;
    }
    [[nodiscard]] bool rename(std::uint32_t id,ResourceText title){
        if(blank(title)||!find_id(id))return false;
        entries_.at(static_cast<std::int32_t>(id)).resource.title=std::move(title);
        return true;
    }
    // Use typed predicates rather than interpolating a DB expression.
    // Caller supplies the invariant Unicode case-fold function. Unlike the
    // managed implementation, the declared search predicates are applied.
    template<class Lower>
    [[nodiscard]] std::vector<NativeAudioLogEntry> search(const NativeHistorySearchQuery& query,Lower&& lower)const{
        std::vector<const NativeAudioLogEntry*> selected;
        if(query.max_results<=0)return {};
        std::optional<ResourceText> folded;
        if(query.title_part&&!query.title_part->empty())folded=lower(*query.title_part);
        for(const auto& [id,entry]:entries_){
            (void)id;
            if(query.user_uid&&entry.user_uid!=query.user_uid)continue;
            if(query.last_invoked_after_ticks&&entry.utc_ticks<*query.last_invoked_after_ticks)continue;
            if(folded&&(!entry.resource.title||lower(*entry.resource.title).find(*folded)==ResourceText::npos))continue;
            selected.push_back(&entry);
        }
        auto count=std::min(selected.size(),static_cast<std::size_t>(query.max_results));
        std::partial_sort(selected.begin(),selected.begin()+static_cast<std::ptrdiff_t>(count),selected.end(),
            [](auto a,auto b){return a->utc_ticks!=b->utc_ticks?a->utc_ticks>b->utc_ticks:a->id>b->id;});
        std::vector<NativeAudioLogEntry> result;result.reserve(count);
        for(std::size_t i=0;i<count;++i)result.push_back(*selected[i]);
        return result;
    }
    [[nodiscard]] std::vector<NativeAudioLogEntry> snapshot()const{
        std::vector<NativeAudioLogEntry> result;result.reserve(size());
        for(const auto& [id,entry]:entries_){(void)id;result.push_back(entry);}
        return result;
    }
    [[nodiscard]] std::uint32_t allocation_high_watermark()const noexcept{return high_watermark_;}
    [[nodiscard]] std::vector<std::int32_t> deleted_ids()const{return {unused_.begin(),unused_.end()};}
    [[nodiscard]] bool restore_allocator(std::uint32_t watermark,std::span<const std::int32_t> deleted){
        if(watermark<highest_id()||watermark>static_cast<std::uint32_t>(std::numeric_limits<std::int32_t>::max())||deleted.size()>capacity_)return false;
        std::set<std::int32_t> seen;
        for(auto id:deleted)if(id<=0||static_cast<std::uint32_t>(id)>watermark||entries_.contains(id)||!seen.insert(id).second)return false;
        std::deque<std::int32_t> next(deleted.begin(),deleted.end());
        unused_.swap(next);high_watermark_=watermark;return true;
    }
    // Legacy type-name migration, without modifying an on-disk database.
    static void upgrade_v0_resource(NativeAudioResource& r){
        if(r.audio_type==u"MediaLink")r.audio_type=u"media";
        else if(r.audio_type==u"Youtube")r.audio_type=u"youtube";
        else if(r.audio_type==u"Soundcloud")r.audio_type=u"soundcloud";
        else if(r.audio_type==u"Twitch")r.audio_type=u"twitch";
    }
private:
    std::size_t capacity_;
    std::uint32_t high_watermark_=0;
    std::map<std::int32_t,NativeAudioLogEntry> entries_;
    std::map<ResourceText,std::int32_t,std::less<>> keys_;
    std::deque<std::int32_t> unused_;
    static bool valid_ticks(std::int64_t t)noexcept{return t>=0&&t<=3155378975999999999LL;}
    static bool blank(std::u16string_view text)noexcept{
        return std::all_of(text.begin(),text.end(),[](char16_t c){
            return (c>=9&&c<=13)||c==32||c==0x85||c==0xa0||c==0x1680||
                (c>=0x2000&&c<=0x200a)||c==0x2028||c==0x2029||c==0x202f||c==0x205f||c==0x3000;
        });
    }
};
} // namespace mssv
