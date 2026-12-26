// TS3AudioBot contributors. Licensed under OSL-3.0.
// Legacy-compatible playlist file format, serialized native directory owner.
#pragma once
#include "mssv/native_playlist_codec.h"
#include "mssv/native_config_repository.h"
#include <sys/file.h>
namespace mssv {
class NativePlaylistStore {
    using I=NativeConfigIo;
    native_config_io_detail::Fd dir_;
    bool ready_=false;
    std::uint64_t revision_=1;
    static bool valid(std::string_view id)noexcept{return native_config_io_detail::name_ok(id);}
    I settle(I status)noexcept{
        if(status==I::ok)++revision_;
        if(status==I::uncertain)ready_=false;
        return status;
    }
    I save(std::string_view id,const NativePlaylist& list,bool replace,
        const native_config_io_detail::PublishCheck& publish={}){
        if(!ready_||!valid(id)||revision_==UINT64_MAX)return I::invalid;
        auto raw=NativePlaylistCodec::encode(list);if(!raw)return I::invalid;
        return settle(native_config_io_detail::write_file(dir_.value,std::string(id).c_str(),*raw,replace,publish));
    }
public:
    explicit NativePlaylistStore(int directory):dir_(native_config_io_detail::open_dir(directory,".")){
        if(dir_)ready_=flock(dir_.value,LOCK_EX|LOCK_NB)==0;
    }
    NativePlaylistStore(const NativePlaylistStore&)=delete;
    NativePlaylistStore& operator=(const NativePlaylistStore&)=delete;
    [[nodiscard]] bool ready()const noexcept{return ready_;}
    [[nodiscard]] std::optional<std::uint64_t> revision()const noexcept{return ready_?std::optional(revision_):std::nullopt;}
    struct Read {I status;std::optional<NativePlaylist> list;};
    [[nodiscard]] Read read(std::string_view id)const{
        if(!ready_||!valid(id))return {I::invalid,{}};
        std::string raw;
        auto status=native_config_io_detail::read_file(dir_.value,std::string(id).c_str(),raw);
        if(status!=I::ok)return {status,{}};
        auto decoded=NativePlaylistCodec::decode(raw);
        // Unknown/obsolete records must not disappear during a rewrite.
        // Fail closed until an explicit offline conversion admits them.
        if(!decoded||decoded->skipped||decoded->version<0)return {I::invalid,{}};
        return {I::ok,std::move(decoded->playlist)};
    }
    [[nodiscard]] I create(std::string_view id,std::u16string_view title,
        const native_config_io_detail::PublishCheck& publish={}){
        NativePlaylist list;list.set_title(title);return save(id,list,false,publish);
    }
    template<class Edit>[[nodiscard]] I edit(std::string_view id,Edit&& edit,
        const native_config_io_detail::PublishCheck& publish={}){
        auto old=read(id);if(!old.list)return old.status;
        auto status=edit(*old.list);if(status!=I::ok)return status;
        return save(id,*old.list,true,publish);
    }
    [[nodiscard]] I import(std::uint64_t expected,std::string_view id,const NativePlaylist& incoming){
        if(!revision()||expected!=*revision()||!valid(id)||!incoming.size())return I::invalid;
        auto existing=read(id);
        if(existing.status==I::missing){
            NativePlaylist next=incoming;
            auto title=native_utf8_to_utf16(id);if(!title)return I::invalid;
            next.set_title(*title);return save(id,next,false);
        }
        if(!existing.list)return existing.status;
        if(incoming.size()>NativePlaylist::max_songs-existing.list->size())return I::invalid;
        if(existing.list->add_range(incoming.items())!=PlaylistEdit::ok)return I::invalid;
        return save(id,*existing.list,true);
    }
    // The local worker supplies both its publication claim and its media
    // admission predicate. Generic callers retain their existing behavior.
    [[nodiscard]] I merge(std::string_view destination,std::string_view source,
        const native_config_io_detail::PublishCheck& publish={},
        const std::function<bool(const NativePlaylist&)>& admit={}){
        auto other=read(source);if(!other.list)return other.status;
        if(admit&&!admit(*other.list))return I::invalid;
        return edit(destination,[&](NativePlaylist& list){
            if(admit&&!admit(list))return I::invalid;
            if(other.list->size()>NativePlaylist::max_songs-list.size())return I::invalid;
            if(other.list->size()==0)return I::ok;
            return list.add_range(other.list->items())==PlaylistEdit::ok?I::ok:I::invalid;
        },publish);
    }
    [[nodiscard]] I erase(std::string_view id,const native_config_io_detail::PublishCheck& publish={},
        std::optional<std::uint64_t> expected_revision={}){
        using namespace native_config_io_detail;
        if(!ready_||!valid(id)||revision_==UINT64_MAX||
            (expected_revision&&*expected_revision!=revision_)||!safe_dir(dir_.value))return I::invalid;
        auto name=std::string(id);
        struct stat before{},after{};
        if(fstatat(dir_.value,name.c_str(),&before,AT_SYMLINK_NOFOLLOW)!=0)
            return errno==ENOENT?I::missing:I::io_error;
        if(!safe_file(before))return I::invalid;
        auto existing=read(id);if(!existing.list)return existing.status;
        if(fstatat(dir_.value,name.c_str(),&after,AT_SYMLINK_NOFOLLOW)!=0||!same(before,after))return I::io_error;
        // The serialized directory owner excludes cooperating writers.
        // Cancellation must win before the irreversible unlink.
        if(publish&&!publish())return I::invalid;
        if(unlinkat(dir_.value,name.c_str(),0)!=0)return I::io_error;
        return settle(sync(dir_.value)?I::ok:I::uncertain);
    }
    [[nodiscard]] std::optional<std::vector<NativePlaylistInfo>> list(std::string_view contains={})const{
        if(!ready_||contains.size()>64)return {};
        auto files=native_config_io_detail::entries(dir_.value);if(!files)return {};
        std::vector<NativePlaylistInfo> out;
        for(auto& id:*files){
            if(!valid(id)||id.find(contains)==id.npos)continue;
            if(out.size()>=256)return {};
            auto row=read(id);if(!row.list)return {};
            auto name=native_utf8_to_utf16(id);if(!name)return {};
            out.push_back({std::move(*name),row.list->title(),row.list->size(),0,{}});
        }
        return out;
    }
};
}
