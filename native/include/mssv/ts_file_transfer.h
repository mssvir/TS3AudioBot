// TSLib contributors. Licensed under OSL-3.0.
// Bounded owner-driven file transfer. The trusted owner negotiates the
// transfer over its authenticated session and connects to the same peer.
#pragma once
#include <array>
#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <algorithm>
#include <openssl/crypto.h>
#include <openssl/evp.h>
#include <memory>
namespace mssv::ts {
enum class NativeTransferDirection{upload,download};
enum class NativeTransferStatus{waiting,transfering,done,cancelled,failed};
class NativeFileTransfer {
public:
    using Read=std::function<std::optional<std::size_t>(std::span<unsigned char>)>;
    using Write=std::function<std::optional<std::size_t>(std::span<const unsigned char>)>;
    struct Plan {std::uint64_t epoch=0,size=0,offset=0;std::uint16_t client_id=0,server_id=0,port=0;NativeTransferDirection direction;};
private:
    Plan plan_{};
    NativeTransferStatus status_=NativeTransferStatus::waiting;
    std::string key_;
    std::array<unsigned char,65536> buffer_{};
    std::size_t key_sent_=0,start_=0,end_=0;
    std::uint64_t position_=0,deadline_=0;
    std::unique_ptr<EVP_MD_CTX,decltype(&EVP_MD_CTX_free)> md5_{nullptr,&EVP_MD_CTX_free};
    std::optional<std::array<unsigned char,16>> digest_;
    bool entered_=false;
    void wipe()noexcept{if(!key_.empty())OPENSSL_cleanse(key_.data(),key_.size());key_.clear();}
    NativeTransferStatus fail()noexcept{wipe();status_=NativeTransferStatus::failed;return status_;}
    NativeTransferStatus finish(){
        if(md5_){
            std::array<unsigned char,16> sum{};unsigned len=0;
            if(EVP_DigestFinal_ex(md5_.get(),sum.data(),&len)!=1||len!=sum.size())return fail();digest_=sum;
        }
        wipe();status_=NativeTransferStatus::done;return status_;
    }
public:
    NativeFileTransfer()=default;
    NativeFileTransfer(const NativeFileTransfer&)=delete;
    NativeFileTransfer& operator=(const NativeFileTransfer&)=delete;
    ~NativeFileTransfer(){wipe();OPENSSL_cleanse(buffer_.data(),buffer_.size());}
    bool begin(Plan plan,std::string_view key,std::uint64_t now,std::uint64_t deadline,bool md5){
        if(entered_||status_!=NativeTransferStatus::waiting||!plan.epoch||!plan.client_id||!plan.server_id||!plan.port||
            plan.offset>plan.size||key.empty()||key.size()>256||deadline<=now)return false;
        for(unsigned char c:key)if(c<=32||c>=127)return false;
        if(md5){
            if(plan.direction!=NativeTransferDirection::upload||plan.offset)return false;
            md5_.reset(EVP_MD_CTX_new());if(!md5_||EVP_DigestInit_ex(md5_.get(),EVP_md5(),nullptr)!=1)return false;
        }
        plan_=plan;key_=key;position_=plan.offset;deadline_=deadline;status_=NativeTransferStatus::transfering;return true;
    }
    // All callbacks are nonblocking; zero is backpressure, null is failure.
    // Local stream already positioned to plan.offset. Never copy excess
    // bytes beyond the negotiated total. Owner schedules readiness and timeout.
    NativeTransferStatus step(std::uint64_t epoch,std::uint64_t now,const Read& local_read,const Write& local_write,
        const Read& network_read,const Write& network_write){
        if(status_!=NativeTransferStatus::transfering||entered_||epoch!=plan_.epoch)return status_;
        if(now>=deadline_)return fail();
        entered_=true;struct Reset{bool& v;~Reset(){v=false;}} reset{entered_};
        try{
            if(key_sent_<key_.size()){
                if(!network_write)return fail();
                auto bytes=std::span(reinterpret_cast<const unsigned char*>(key_.data()+key_sent_),key_.size()-key_sent_);
                auto n=network_write(bytes);if(!n||*n>bytes.size())return fail();key_sent_+=*n;
                if(key_sent_==key_.size()){wipe();key_sent_=0;}
                return status_;
            }
            if(position_==plan_.size&&start_==end_)return finish();
            auto& reader=plan_.direction==NativeTransferDirection::upload?local_read:network_read;
            auto& writer=plan_.direction==NativeTransferDirection::upload?network_write:local_write;
            if(!reader||!writer)return fail();
            if(start_==end_){
                auto limit=static_cast<std::size_t>(std::min<std::uint64_t>(buffer_.size(),plan_.size-position_));
                auto n=reader(std::span(buffer_).first(limit));if(!n||*n>limit)return fail();
                start_=0;end_=*n;if(!end_)return status_;
            }
            auto pending=std::span<const unsigned char>(buffer_).subspan(start_,end_-start_);
            auto n=writer(pending);if(!n||*n>pending.size())return fail();
            if(md5_&&*n&&EVP_DigestUpdate(md5_.get(),pending.data(),*n)!=1)return fail();
            position_+=*n;start_+=*n;
            return position_==plan_.size&&start_==end_?finish():status_;
        }catch(...){return fail();}
    }
    bool cancel(std::uint64_t epoch)noexcept{
        if(entered_||epoch!=plan_.epoch||status_!=NativeTransferStatus::transfering)return false;
        wipe();status_=NativeTransferStatus::cancelled;return true;
    }
    NativeTransferStatus status()const noexcept{return status_;}
    std::uint64_t position()const noexcept{return position_;}
    const auto& md5()const noexcept{return digest_;}
};
}
