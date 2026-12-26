// Licensed under OSL-3.0. Named local playlist storage on one service worker.
#pragma once
#include "mssv/linux_worker_wake.h"
#include "mssv/native_local_media.h"
#include "mssv/native_playlist_store.h"
#include "mssv/shared_worker_pool.h"
#include <atomic>
#include <limits>

namespace mssv::ts {
class LocalPlaylistJobs {
public:
    using Clock=std::chrono::steady_clock;
    enum class Action {read,create,append,title,move,remove_item,item_title,clear,merge,delete_prepare,erase};
    struct Operation {
        Action action=Action::read;
        std::string id;
        ResourceText title{};
        std::optional<audio::LocalMediaFile> file{};
        std::size_t from=0,to=0;
        std::string source{};
        std::uint64_t confirmation=0;
        std::optional<std::uint64_t> expected_revision{};
    };
    struct Request {
        std::uint64_t route;
        Operation operation;
        Clock::time_point deadline;
    };
    struct Result {
        std::uint64_t token,route;
        NativeConfigIo status=NativeConfigIo::invalid;
        bool cancelled=false;
        std::optional<NativePlaylist> playlist{};
        std::optional<std::uint64_t> revision{};
        [[nodiscard]] bool ok() const noexcept {return !cancelled&&status==NativeConfigIo::ok;}
    };

    // The store lock and all mutations belong to this single worker.
    explicit LocalPlaylistJobs(std::shared_ptr<NativePlaylistStore> store,bool writable=false)
        :store_(std::move(store)),writable_(writable),ready_(store_&&store_->ready()),
         pool_(&LinuxWorkerWake::notify,&wake_){}
    LocalPlaylistJobs(const LocalPlaylistJobs&)=delete;
    LocalPlaylistJobs& operator=(const LocalPlaylistJobs&)=delete;
    ~LocalPlaylistJobs(){shutdown();}

    [[nodiscard]] bool ready() const noexcept {return ready_&&wake_.fd()>=0;}
    [[nodiscard]] bool writable() const noexcept {return writable_;}
    [[nodiscard]] int fd() const noexcept {return wake_.fd();}
    [[nodiscard]] bool drain_wake() noexcept {return wake_.drain();}

    [[nodiscard]] std::optional<std::uint64_t> submit(Request request)
    {
        if(closed_||!ready()||!request.route||request.deadline<=Clock::now()||
            !native_config_io_detail::name_ok(request.operation.id)||
            (request.operation.action==Action::merge&&!native_config_io_detail::name_ok(request.operation.source))||
            (request.operation.action==Action::erase&&!request.operation.expected_revision)||
            (request.operation.action!=Action::read&&!writable_)||serial_==std::numeric_limits<std::uint64_t>::max())return {};
        for(std::size_t i=0;i<jobs_.size();++i){
            auto& slot=jobs_[i];
            if(slot)continue;
            const auto token=++serial_;
            slot=std::make_unique<Job>(std::move(request),*store_,token);
            if(pool_.submit({i+1,&Job::run,slot.get()}))return token;
            slot.reset();return {};
        }
        return {};
    }

    // Cancellation and the publication boundary race on the same state.
    // Once the worker claims publication, it returns the real storage
    // result even if the requester's connection subsequently goes away.
    [[nodiscard]] bool cancel(std::uint64_t token,std::uint64_t route) noexcept
    {
        for(auto& slot:jobs_)if(slot&&slot->result.token==token&&slot->result.route==route)
            return slot->cancel();
        return false;
    }

    [[nodiscard]] std::optional<Result> take()
    {
        const auto done=pool_.take();
        if(!done)return {};
        auto& slot=jobs_[done->token-1];
        if(slot->gate.load()!=Gate::publishing&&(done->state==WorkerCompletionState::cancelled||
            slot->gate.load()==Gate::cancelled||Clock::now()>=slot->request.deadline)){
            slot->result.cancelled=true;
            slot->result.playlist.reset();
            slot->result.revision.reset();
        }
        auto result=std::move(slot->result);
        slot.reset();
        return result;
    }

    void shutdown()
    {
        if(closed_)return;
        closed_=true;
        for(auto& slot:jobs_)if(slot)(void)slot->cancel();
        pool_.shutdown();
    }
private:
    static constexpr std::size_t capacity=32;
    enum class Gate {open,cancelled,publishing};
    struct Job {
        Job(Request work,NativePlaylistStore& storage,std::uint64_t token)
            :request(std::move(work)),store(storage),result{token,request.route}{}
        Request request;
        NativePlaylistStore& store;
        Result result;
        std::atomic<Gate> gate{Gate::open};

        bool cancel() noexcept
        {
            auto expected=Gate::open;
            return gate.compare_exchange_strong(expected,Gate::cancelled)||expected==Gate::cancelled;
        }
        bool cancelled(std::stop_token stop) noexcept
        {
            if(stop.stop_requested()||Clock::now()>=request.deadline)(void)cancel();
            return gate.load()==Gate::cancelled;
        }
        static bool local_resource(const NativeAudioResource& resource)
        {
            if(resource.audio_type!=u"local"&&resource.audio_type!=u"media")return false;
            const auto path=native_utf16_to_utf8(resource.resource_id);
            return path&&audio::LocalMediaFile::parse(*path).has_value();
        }
        void read(std::stop_token stop)
        {
            auto stored=store.read(request.operation.id);
            if(!stored.list){result.status=stored.status;return;}
            if(!stored.list->size()){result.status=NativeConfigIo::missing;return;}
            NativePlaylist local;
            for(const auto& item:stored.list->items()){
                if(cancelled(stop))return;
                const auto& resource=item.resource;
                if(!local_resource(resource))return;
                // A saved provider or owner field never authorizes decoding.
                if(local.add({{resource.resource_id,{},u"local",{}},{}})!=PlaylistEdit::ok)return;
            }
            result.playlist=std::move(local);
            result.status=NativeConfigIo::ok;
        }
        NativeConfigIo edit(std::stop_token stop)
        {
            using Status=NativeConfigIo;
            const auto& op=request.operation;
            const native_config_io_detail::PublishCheck publish=[this,stop]{
                if(cancelled(stop))return false;
                auto expected=Gate::open;
                return gate.compare_exchange_strong(expected,Gate::publishing);
            };
            if(op.action==Action::delete_prepare){
                auto existing=store.read(op.id);
                if(existing.status!=Status::ok)return existing.status;
                if(!existing.list||cancelled(stop))return Status::invalid;
                result.revision=store.revision();
                return result.revision?Status::ok:Status::invalid;
            }
            if(op.action==Action::erase)return op.expected_revision?
                store.erase(op.id,publish,op.expected_revision):Status::invalid;
            if(op.action==Action::create)return store.create(op.id,op.title,publish);
            if(op.action==Action::merge)return store.merge(op.id,op.source,publish,[&](const NativePlaylist& list){
                return !cancelled(stop)&&std::ranges::all_of(list.items(),[&](const NativePlaylistItem& item){
                    return !cancelled(stop)&&local_resource(item.resource);
                });
            });
            return store.edit(op.id,[&](NativePlaylist& list){
                if(cancelled(stop))return Status::invalid;
                switch(op.action){
                case Action::title:list.set_title(op.title);return Status::ok;
                case Action::move:return list.move_item(op.from,op.to)==PlaylistEdit::ok?Status::ok:Status::invalid;
                case Action::remove_item:return list.remove_at(op.from)==PlaylistEdit::ok?Status::ok:Status::invalid;
                case Action::item_title:
                    if(op.title.empty()||op.title.size()>NativePlaylist::max_title||
                        std::ranges::any_of(op.title,[](char16_t c){return c<32||c==127;}))return Status::invalid;
                    return list.rename_item(op.from,op.title)==PlaylistEdit::ok?Status::ok:Status::invalid;
                case Action::clear:list.clear();return Status::ok;
                case Action::append:{
                    if(!op.file)return Status::invalid;
                    auto path=native_utf8_to_utf16(op.file->path());
                    if(!path)return Status::invalid;
                    return list.add({{std::move(*path),{},u"local",{}},{}})==PlaylistEdit::ok?Status::ok:Status::invalid;
                }
                default:return Status::invalid;
                }
            },publish);
        }
        static void run(void* context,std::stop_token stop) noexcept
        {
            auto& job=*static_cast<Job*>(context);
            if(job.cancelled(stop))return;
            try{
                if(job.request.operation.action==Action::read)job.read(stop);
                else job.result.status=job.edit(stop);
            }catch(...){
                job.result.status=NativeConfigIo::io_error;
                job.result.playlist.reset();
            }
        }
    };

    std::shared_ptr<NativePlaylistStore> store_;
    bool writable_,ready_,closed_=false;
    std::uint64_t serial_=0;
    LinuxWorkerWake wake_;
    std::array<std::unique_ptr<Job>,capacity> jobs_{};
    SharedWorkerPool<1,capacity> pool_;
};
}
