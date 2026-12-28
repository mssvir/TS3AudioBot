// TS3AudioBot - An advanced Musicbot for Teamspeak 3
// Copyright (C) 2017 TS3AudioBot contributors
// Port of ResourceFactories/AudioTags/M3uReader.cs.
// Licensed under the Open Software License v. 3.0.
#pragma once
#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace mssv {
struct NativeM3uEntry {
    std::string track_url;
    std::optional<std::string> title,stream_meta;
};
enum class M3uStatus { reading,complete,invalid,too_long };
// Incremental byte parser: accepts fragmented CR/LF and complete final
// line. URI validation is injected by the resolver (no URL is fetched here).
// Results are withheld until finish succeeds; malformed metadata fails closed.
template<class UriValidator>
class NativeM3uReader {
public:
    static constexpr std::size_t max_line=4096,max_lines=1000;
    explicit NativeM3uReader(UriValidator validate):validate_(std::move(validate)){}
    [[nodiscard]] M3uStatus status()const noexcept{return status_;}
    [[nodiscard]] bool feed(std::string_view chunk) {
        if(status_!=M3uStatus::reading)return false;
        for(char ch:chunk){
            if(after_cr_){after_cr_=false;if(ch=='\n')continue;}
            if(ch=='\r'||ch=='\n'){
                if(!emit_line())return false;
                after_cr_=ch=='\r';
            }else{
                if(line_.size()>=max_line-1)return fail(M3uStatus::too_long);
                if(ch=='\0')return fail(M3uStatus::invalid);
                line_.push_back(ch);
            }
        }
        return true;
    }
    [[nodiscard]] bool finish() {
        if(status_!=M3uStatus::reading)return false;
        if(!line_.empty()&&!emit_line())return false;
        status_=M3uStatus::complete;return true;
    }
    [[nodiscard]] const std::vector<NativeM3uEntry>* entries()const noexcept{
        return status_==M3uStatus::complete?&entries_:nullptr;
    }
private:
    UriValidator validate_;
    M3uStatus status_=M3uStatus::reading;
    std::string line_;
    std::size_t lines_=0;
    bool after_cr_=false;
    std::optional<std::string> title_,meta_;
    std::vector<NativeM3uEntry> entries_;
    bool fail(M3uStatus s){status_=s;line_.clear();entries_.clear();title_.reset();meta_.reset();return false;}
    bool emit_line(){
        if(++lines_>max_lines)return fail(M3uStatus::too_long);
        std::string_view line=line_;
        if(lines_==1&&line.starts_with("\xef\xbb\xbf"))line.remove_prefix(3);
        if(!line.empty()){
            if(line.front()=='#'){
                if(line.starts_with("#EXTINF:")){
                    auto data=line.substr(8);auto comma=data.find(',');
                    if(comma!=data.npos)title_=std::string(data.substr(comma+1));
                }else if(line.starts_with("#EXT-X-STREAM-INF:")){
                    meta_=std::string(line.substr(18));
                }else if(line=="#EXTINF"||line=="#EXT-X-STREAM-INF"){
                    return fail(M3uStatus::invalid);
                }
            }else{
                if(validate_(line))entries_.push_back({std::string(line),std::move(title_),std::move(meta_)});
                title_.reset();meta_.reset();
            }
        }
        line_.clear();return true;
    }
};
} // namespace mssv
