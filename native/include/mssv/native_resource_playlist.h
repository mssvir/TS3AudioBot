// TS3AudioBot - An advanced Musicbot for Teamspeak 3
// Copyright (C) 2017 TS3AudioBot contributors
// Port of AudioResource, SongInfo, PlayInfo, PlayResource and Playlist models.
// Licensed under the Open Software License v. 3.0.
#pragma once
#include "mssv/playlist_cursor.h"
#include <algorithm>
#include <chrono>
#include <cstddef>
#include <map>
#include <memory>
#include <iterator>
#include <cstdint>
#include <ratio>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace mssv {
// UTF-16 retains managed string/offset semantics; UTF-8 conversion belongs
// to the external I/O adapter. These values never authorize a media URL.
using ResourceText = std::u16string;
using ResourceTicks = std::chrono::duration<std::int64_t,std::ratio<1,10000000>>;
struct NativeAudioResource {
    ResourceText resource_id;
    std::optional<ResourceText> title;
    ResourceText audio_type;
    std::optional<std::map<ResourceText,ResourceText,std::less<>>> additional;
    [[nodiscard]] ResourceText legacy_unique_id() const { return resource_id + audio_type; }
    [[nodiscard]] bool add(ResourceText key, ResourceText value) {
        if (!additional) additional.emplace();
        return additional->emplace(std::move(key),std::move(value)).second;
    }
    [[nodiscard]] const ResourceText* get(std::u16string_view key) const {
        if (!additional) return nullptr;
        auto it=additional->find(key);
        return it==additional->end()?nullptr:&it->second;
    }
    [[nodiscard]] bool operator==(const NativeAudioResource& other) const noexcept {
        return audio_type==other.audio_type && resource_id==other.resource_id;
    }
    [[nodiscard]] ResourceText describe() const { return audio_type+u" ID:"+resource_id; }
};
struct NativeSongInfo {
    std::optional<ResourceText> title,track,artist;
    std::optional<ResourceTicks> length;
};
struct NativePlayInfo {
    std::optional<ResourceText> resource_owner_uid;
    std::optional<ResourceTicks> start_offset;
    void merge_missing(const NativePlayInfo& other) {
        if(!resource_owner_uid)resource_owner_uid=other.resource_owner_uid;
        if(!start_offset)start_offset=other.start_offset;
    }
};
[[nodiscard]] inline std::optional<NativePlayInfo> merge_play_info(
    std::optional<NativePlayInfo> self,const std::optional<NativePlayInfo>& other) {
    if(!self)return other;
    if(other)self->merge_missing(*other);
    return self;
}
struct NativePlayResource {
    NativeAudioResource resource;
    ResourceText play_uri; // literal, including HLS query and fragments
    std::optional<NativePlayInfo> play_info;
    std::optional<NativeSongInfo> song_info;
    bool temporary_file=false;
    std::optional<ResourceText> temporary_file_path;
    bool icy_stream=false;
    std::shared_ptr<const std::vector<std::byte>> embedded_image{};
    // No implicit arbitrary pathname deletion. The playback owner supplies
    // an admitted scratch-file cleanup operation. Keep custody on failure.
    template<class Cleanup>
    [[nodiscard]] bool cleanup_temporary(Cleanup&& cleanup) {
        if(!temporary_file||!temporary_file_path||temporary_file_path->empty())return true;
        if(!cleanup(*temporary_file_path))return false;
        temporary_file=false;
        temporary_file_path.reset();
        return true;
    }
    [[nodiscard]] ResourceText describe() const { return resource.describe(); }
};
struct NativePlaylistItem {
    NativeAudioResource resource;
    std::optional<NativePlayInfo> play_info;
    [[nodiscard]] static NativePlaylistItem from(const NativePlayResource& play) {
        return {play.resource,play.play_info};
    }
    [[nodiscard]] ResourceText describe() const {
        if(resource.title)return *resource.title;
        return resource.audio_type+u": "+resource.resource_id;
    }
};
enum class PlaylistEdit { ok,full,bad_index };
class NativePlaylist {
public:
    static constexpr std::size_t max_songs=1000,max_title=256;
    [[nodiscard]] const ResourceText& title()const noexcept{return title_;}
    void set_title(std::u16string_view title) {
        ResourceText next;
        next.reserve(std::min(title.size(),max_title));
        for(auto c:title) {
            if(c==u'\r'||c==u'\n')continue;
            if(next.size()==max_title)break;
            next.push_back(c);
        }
        // Do not create an unpaired UTF-16 high surrogate on truncation.
        if(!next.empty()&&next.back()>=0xd800&&next.back()<=0xdbff)next.pop_back();
        title_=std::move(next);
    }
    [[nodiscard]] std::span<const NativePlaylistItem> items()const noexcept{return items_;}
    [[nodiscard]] std::size_t size()const noexcept{return items_.size();}
    [[nodiscard]] const NativePlaylistItem& at(std::size_t i)const{return items_.at(i);}
    [[nodiscard]] PlaylistEdit add(NativePlaylistItem item) {
        if(size()>=max_songs)return PlaylistEdit::full;
        items_.push_back(std::move(item));return PlaylistEdit::ok;
    }
    [[nodiscard]] PlaylistEdit add_range(std::span<const NativePlaylistItem> input) {
        if(size()>=max_songs)return PlaylistEdit::full;
        auto n=std::min(input.size(),max_songs-size());
        // Copy before modifying to support a range borrowed from this list.
        std::vector<NativePlaylistItem> copy(input.begin(),input.begin()+static_cast<std::ptrdiff_t>(n));
        items_.insert(items_.end(),std::make_move_iterator(copy.begin()),std::make_move_iterator(copy.end()));
        return PlaylistEdit::ok;
    }
    [[nodiscard]] PlaylistEdit insert(std::size_t i,NativePlaylistItem item) {
        if(size()>=max_songs)return PlaylistEdit::full;
        if(i>size())return PlaylistEdit::bad_index;
        items_.insert(items_.begin()+static_cast<std::ptrdiff_t>(i),std::move(item));
        return PlaylistEdit::ok;
    }
    [[nodiscard]] PlaylistEdit remove_at(std::size_t i) {
        if(i>=size())return PlaylistEdit::bad_index;
        items_.erase(items_.begin()+static_cast<std::ptrdiff_t>(i));return PlaylistEdit::ok;
    }
    [[nodiscard]] PlaylistEdit move_item(std::size_t from,std::size_t to){
        if(from>=size()||to>=size())return PlaylistEdit::bad_index;
        if(from<to)std::rotate(items_.begin()+from,items_.begin()+from+1,items_.begin()+to+1);
        else if(from>to)std::rotate(items_.begin()+to,items_.begin()+from,items_.begin()+from+1);
        return PlaylistEdit::ok;
    }
    [[nodiscard]] PlaylistEdit rename_item(std::size_t i,ResourceText title){
        if(i>=size())return PlaylistEdit::bad_index;
        items_[i].resource.title=std::move(title);return PlaylistEdit::ok;
    }
    void clear()noexcept{items_.clear();}
private:
    ResourceText title_;
    std::vector<NativePlaylistItem> items_;
};
// Wire naming is handled by the serializer, not by implicit reflection.
struct NativePlaylistMeta { std::size_t count=0; ResourceText title; int version=-1; };
struct NativePlaylistItemGetData {
    std::optional<ResourceText> link,title,audio_type;
};
struct NativePlaylistInfo {
    ResourceText id,title;
    std::size_t song_count=0,display_offset=0;
    std::optional<std::vector<NativePlaylistItemGetData>> items;
};
template<class RestoreLink>
[[nodiscard]] NativePlaylistItemGetData to_playlist_api(const NativePlaylistItem& item,RestoreLink&& restore) {
    return {restore(item.resource),item.resource.title,item.resource.audio_type};
}
} // namespace mssv
