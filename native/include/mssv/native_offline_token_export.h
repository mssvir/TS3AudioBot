// TS3AudioBot contributors. Licensed under OSL-3.0.
// Native offline token snapshot serializer. LiteDB row extraction is separate.
#pragma once
#include "mssv/native_token_snapshot.h"
#include "mssv/native_json.h"
#include <algorithm>
#include <array>
#include <memory>
#include <span>
namespace mssv {
struct NativeOfflineTokenRow {
    std::string_view uid,token;
    std::int64_t utc_ticks;
};
// The caller owns a consistent, complete offline source and clears the
// source credentials. A missing collection must not be interpreted as empty.
// Output is never partially published and is cleansed on destruction.
class NativeOfflineTokenExport {
public:
    static constexpr std::size_t capacity=128;
    static constexpr std::string_view header="MSSV_API_TOKENS_V1\n";
    static constexpr std::size_t max_bytes=header.size()+capacity*(128+1+256+1+19+1);
    NativeOfflineTokenExport(const NativeOfflineTokenExport&)=delete;
    NativeOfflineTokenExport& operator=(const NativeOfflineTokenExport&)=delete;
    ~NativeOfflineTokenExport(){OPENSSL_cleanse(bytes_.data(),bytes_.size());}
    [[nodiscard]] std::string_view bytes()const noexcept{return {bytes_.data(),size_};}
    [[nodiscard]] std::size_t count()const noexcept{return count_;}
    [[nodiscard]] static std::unique_ptr<NativeOfflineTokenExport> from_rows(
        std::span<const NativeOfflineTokenRow> rows,bool collection_present){
        if(!collection_present||rows.size()>capacity)return {};
        auto out=std::unique_ptr<NativeOfflineTokenExport>(new NativeOfflineTokenExport);
        struct Key{std::size_t index;std::u16string uid;};
        std::vector<Key> order;order.reserve(rows.size());
        for(std::size_t i=0;i<rows.size();++i){
            auto& row=rows[i];
            if(!ts::api_auth_detail::valid_credential(row.uid,128)||row.uid.find(':')!=row.uid.npos||
                !ts::api_auth_detail::valid_credential(row.token,256)||!TokenExpiry::valid(row.utc_ticks))return {};
            for(std::size_t j=0;j<i;++j)if(rows[j].uid==row.uid||rows[j].token==row.token)return {};
            auto uid=native_utf8_to_utf16(row.uid);if(!uid)return {};
            order.push_back({i,std::move(*uid)});
        }
        std::sort(order.begin(),order.end(),[](const Key& a,const Key& b){return a.uid<b.uid;});
        if(!out->append(header))return {};
        for(auto& k:order){
            auto& row=rows[k.index];char ticks[20];
            auto v=std::to_chars(ticks,ticks+sizeof ticks,row.utc_ticks);
            if(v.ec!=std::errc{}||!out->append(row.uid)||!out->append("\t")||!out->append(row.token)||
                !out->append("\t")||!out->append({ticks,static_cast<std::size_t>(v.ptr-ticks)})||!out->append("\n"))return {};
        }
        out->count_=rows.size();return out;
    }
private:
    NativeOfflineTokenExport()=default;
    bool append(std::string_view v)noexcept{
        if(v.size()>bytes_.size()-size_)return false;
        std::copy(v.begin(),v.end(),bytes_.begin()+size_);size_+=v.size();return true;
    }
    std::array<char,max_bytes> bytes_{};
    std::size_t size_=0,count_=0;
};
} // namespace mssv
