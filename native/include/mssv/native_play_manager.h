// TS3AudioBot contributors. Licensed under OSL-3.0.
// Serialized PlayManager queue/command state. Workers perform resolution
// and player startup; the owner applies completions with the original ticket.
#pragma once
#include "mssv/native_playlist_codec.h"
#include "mssv/native_call_models.h"
#include "mssv/native_text_util.h"
#include <limits>
namespace mssv {
class NativePlayManager {
public:
    using Ticket=std::uint64_t;
    enum class Phase {idle,resolving,before_start,starting,after_start,resource_stopped,blocked};
    enum class Outcome {accepted,stale,empty,full,exhausted,invalid,busy};
    struct ResolveRequest{Ticket ticket;NativePlaylistItem item;NativeInvokerData invoker;};
private:
    NativePlaylistManager& queue_;
    Ticket serial_=0,ticket_=0,attachment_=0;
    Phase phase_=Phase::idle;
    std::optional<Ticket> deferred_end_;
    std::optional<NativePlayInfoEvent> current_,candidate_;
    std::optional<ResolveRequest> request_;
    NativeInvokerData invoker_=NativeInvokerData::anonymous_user();
    PlaylistMove direction_=PlaylistMove::next;
    bool manual_=true;
    unsigned retries_=0;
    bool issue_ticket(){
        if(serial_==std::numeric_limits<Ticket>::max())return false;
        ticket_=++serial_;request_.reset();candidate_.reset();retries_=0;return true;
    }
    static bool valid(const NativePlaylistItem& item)noexcept{return !item.resource.resource_id.empty()&&!item.resource.audio_type.empty();}
    static bool owner(NativePlaylistItem& item,const NativeInvokerData& who){
        auto uid=native_utf8_to_utf16(who.client_uid.value);if(!uid)return false;
        if(!item.play_info)item.play_info.emplace();
        item.play_info->resource_owner_uid=std::move(*uid);
        return true;
    }
    Outcome select(PlaylistMove dir){
        auto item=queue_.move(dir,manual_);
        if(!item){phase_=Phase::idle;request_.reset();return Outcome::empty;}
        request_=ResolveRequest{ticket_,std::move(*item),invoker_};phase_=Phase::resolving;return Outcome::accepted;
    }
public:
    explicit NativePlayManager(NativePlaylistManager& queue):queue_(queue){}
    [[nodiscard]] Phase phase()const noexcept{return phase_;}
    [[nodiscard]] Ticket ticket()const noexcept{return ticket_;}
    [[nodiscard]] const NativePlayInfoEvent* current()const noexcept{return current_?&*current_:nullptr;}
    [[nodiscard]] const NativePlayInfoEvent* candidate()const noexcept{return candidate_?&*candidate_:nullptr;}
    [[nodiscard]] bool playing()const noexcept{return current_.has_value();}
    [[nodiscard]] const ResolveRequest* request()const noexcept{return request_?&*request_:nullptr;}
    // Owner first cancels pending decoder startup and reclaims any
    // superseded temporary resource. This state never deletes file paths.
    Outcome play_items(const NativeInvokerData& who,std::span<const NativePlaylistItem> items,std::size_t index=0){
        if(phase_==Phase::blocked)return Outcome::busy;
        if(items.empty()||items.size()>NativePlaylist::max_songs||index>=items.size())return Outcome::invalid;
        std::vector<NativePlaylistItem> next(items.begin(),items.end());
        for(auto& item:next)if(!valid(item)||!owner(item,who))return Outcome::invalid;
        if(!issue_ticket())return Outcome::exhausted;
        invoker_=who;direction_=PlaylistMove::next;manual_=true;
        queue_.clear();if(queue_.queue(next)!=PlaylistEdit::ok||!queue_.set_index(static_cast<std::int32_t>(index))){
            phase_=Phase::idle;return Outcome::invalid;
        }
        return select(PlaylistMove::current);
    }
    Outcome enqueue(const NativeInvokerData& who,std::span<const NativePlaylistItem> items){
        if(phase_==Phase::blocked)return Outcome::busy;
        auto size=queue_.current_list().size();
        if(items.empty()||items.size()>NativePlaylist::max_songs-size)return Outcome::full;
        std::vector<NativePlaylistItem> next(items.begin(),items.end());
        for(auto& item:next)if(!valid(item)||!owner(item,who))return Outcome::invalid;
        if(queue_.queue(next)!=PlaylistEdit::ok)return Outcome::full;
        if(playing()||phase_!=Phase::idle)return Outcome::accepted;
        if(!queue_.set_index(static_cast<std::int32_t>(size)))return Outcome::invalid;
        return move(who,PlaylistMove::current,true);
    }
    Outcome jump(const NativeInvokerData& who,std::int32_t index){
        if(phase_==Phase::blocked)return Outcome::busy;
        if(index<0||static_cast<std::size_t>(index)>=queue_.current_list().size())return Outcome::invalid;
        if(serial_==std::numeric_limits<Ticket>::max())return Outcome::exhausted;
        if(!queue_.set_index(index))return Outcome::invalid;
        return move(who,PlaylistMove::current,true);
    }
    Outcome move(const NativeInvokerData& who,PlaylistMove dir,bool manual=true){
        if(phase_==Phase::blocked)return Outcome::busy;
        if(!issue_ticket())return Outcome::exhausted;
        invoker_=who;direction_=dir==PlaylistMove::previous?dir:PlaylistMove::next;manual_=manual;
        return select(dir);
    }
    // Consume a resolution only if current. The worker keeps custody of
    // stale resources and transfers scratch ownership to the player owner.
    Outcome resolved(Ticket ticket,NativePlayResource& play,std::optional<ResourceText> link={}){
        if(ticket!=ticket_||phase_!=Phase::resolving||!request_)return Outcome::stale;
        if(play.play_uri.empty()||std::all_of(play.play_uri.begin(),play.play_uri.end(),[](auto c){return c==u' '||c==u'\t'||c==u'\r'||c==u'\n';}))return Outcome::invalid;
        play.play_info=merge_play_info(play.play_info,request_->item.play_info);
        // Ownership is set by the queue owner, never by the provider.
        if(request_->item.play_info&&request_->item.play_info->resource_owner_uid){
            if(!play.play_info)play.play_info.emplace();
            play.play_info->resource_owner_uid=request_->item.play_info->resource_owner_uid;
        }
        candidate_.emplace(NativePlayInfoEvent{invoker_,play,std::move(link)});
        request_.reset();phase_=Phase::before_start;return Outcome::accepted;
    }
    Outcome before_completed(Ticket ticket){
        if(ticket!=ticket_||phase_!=Phase::before_start)return Outcome::stale;
        phase_=Phase::starting;return Outcome::accepted;
    }
    Outcome start_completed(Ticket ticket,Ticket attachment){
        if(ticket!=ticket_||phase_!=Phase::starting||!candidate_)return Outcome::stale;
        if(!attachment)return Outcome::invalid;
        attachment_=attachment;current_=std::move(candidate_);candidate_.reset();
        phase_=Phase::after_start;return Outcome::accepted;
    }
    Outcome after_completed(Ticket ticket){
        if(ticket!=ticket_||phase_!=Phase::after_start)return Outcome::stale;
        phase_=Phase::idle;return Outcome::accepted;
    }
    // Retrying is bounded to ten subsequent entries and owner-driven.
    Outcome failed(Ticket ticket,bool source_retired){
        if(ticket!=ticket_||(phase_!=Phase::resolving&&phase_!=Phase::before_start&&phase_!=Phase::starting))return Outcome::stale;
        request_.reset();candidate_.reset();
        if(source_retired){current_.reset();attachment_=0;}
        if(retries_>=10||serial_==std::numeric_limits<Ticket>::max()){
            phase_=Phase::idle;return Outcome::exhausted;
        }
        // Each resolver/start retry must have a fresh ticket. Otherwise a
        // late completion from the failed worker could publish as its retry.
        const auto retries=retries_+1;
        if(!issue_ticket()){phase_=Phase::idle;return Outcome::exhausted;}
        retries_=retries;return select(direction_);
    }
    // Natural EOF is coalesced during async hooks; a stale attachment can
    // never advance or stop the replacement source.
    Outcome natural_end(Ticket attachment){
        if(!attachment||attachment!=attachment_||!current_)return Outcome::stale;
        deferred_end_=attachment;return Outcome::accepted;
    }
    [[nodiscard]] bool take_end(){
        if(phase_!=Phase::idle||!deferred_end_)return false;
        auto id=*deferred_end_;deferred_end_.reset();
        if(id!=attachment_||!current_||!issue_ticket())return false;
        invoker_=current_->invoker;current_.reset();attachment_=0;
        manual_=false;direction_=PlaylistMove::next;
        phase_=Phase::resource_stopped;return true;
    }
    Outcome end_hook_completed(Ticket ticket){
        if(ticket!=ticket_||phase_!=Phase::resource_stopped)return Outcome::stale;
        return select(PlaylistMove::next);
    }
    Outcome stop(bool cleanup_ok){
        if(!issue_ticket())return Outcome::exhausted;
        deferred_end_.reset();current_.reset();attachment_=0;
        phase_=cleanup_ok?Phase::idle:Phase::blocked;return cleanup_ok?Outcome::accepted:Outcome::busy;
    }
    bool update(Ticket attachment,const NativeSongInfoChanged& info){
        if(!attachment||attachment!=attachment_||!current_)return false;
        if(info.title)current_->play_resource.resource.title=info.title;
        return true;
    }
    static std::optional<NativePlayInfo> parse_attributes(std::span<const std::string_view> attrs){
        if(attrs.empty())return {};
        NativePlayInfo info;for(auto a:attrs)if(a.starts_with("@"))info.start_offset=native_parse_time(a.substr(1));return info;
    }
};
} // namespace mssv
