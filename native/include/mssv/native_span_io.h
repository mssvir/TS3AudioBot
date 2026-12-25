// Licensed under the Open Software License v. 3.0.
#pragma once
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>
#include <functional>
#include "mssv/native_json.h"
namespace mssv {
template<class T>class NativeSpanSplitter{
    T delimiter_;
    std::span<const T> rest_;
    bool finished_=false;
public:
    NativeSpanSplitter(std::span<const T> input,T delimiter):delimiter_(delimiter),rest_(input){}
    // Borrowed slices refer only to the original backing buffer.
    [[nodiscard]] std::optional<std::span<const T>> next(){
        if(finished_)return {};
        auto it=std::find(rest_.begin(),rest_.end(),delimiter_);
        auto n=static_cast<std::size_t>(it-rest_.begin());
        auto result=rest_.first(n);
        if(it==rest_.end())finished_=true;else rest_=rest_.subspan(n+1);
        return result;
    }
};
template<class T>[[nodiscard]] std::span<const T> native_trim(std::span<const T> s,T value){
    while(!s.empty()&&s.front()==value)s=s.subspan(1);
    while(!s.empty()&&s.back()==value)s=s.first(s.size()-1);
    return s;
}
template<class T>[[nodiscard]] std::span<const T> native_try_segment(std::span<const T> s,std::size_t start){
    return s.subspan(std::min(start,s.size()));
}
template<class T>[[nodiscard]] std::optional<std::span<const T>> native_try_segment(
    std::span<const T> s,std::size_t start,std::size_t count){
    if(start>s.size()||count>s.size()-start)return {};
    return s.subspan(start,count);
}
template<class T>[[nodiscard]] bool native_copy_segment(std::span<const T> src,std::size_t offset,
    std::span<T> dst,std::size_t target,std::size_t count){
    if(offset>src.size()||count>src.size()-offset||target>dst.size()||count>dst.size()-target)return false;
    auto part=src.subspan(offset,count);
    std::vector<T> copy(part.begin(),part.end());
    std::copy(copy.begin(),copy.end(),dst.begin()+static_cast<std::ptrdiff_t>(target));return true;
}
enum class NativeIoStatus{ok,eof,limit,io_error};
struct NativeIoResult{NativeIoStatus status=NativeIoStatus::io_error;std::size_t bytes=0;};
// Transport callback returns actual bytes transferred. No unbounded read
// or write is forwarded. Failed writes conservatively consume their budget.
class NativeLimitedIo{
    std::size_t max_,used_=0;
public:
    explicit NativeLimitedIo(std::size_t limit):max_(limit){}
    [[nodiscard]] std::size_t used()const noexcept{return used_;}
    [[nodiscard]] std::size_t remaining()const noexcept{return max_-used_;}
    template<class Read>[[nodiscard]] NativeIoResult read(std::span<std::byte> out,Read&& read_fn){
        if(out.empty())return {NativeIoStatus::ok,0};
        auto n=std::min(out.size(),remaining());if(!n)return {NativeIoStatus::limit,0};
        auto r=read_fn(out.first(n));
        if(r.bytes>n){used_=max_;return {NativeIoStatus::io_error,0};}
        used_+=r.bytes;return r;
    }
    template<class Write>[[nodiscard]] NativeIoResult write(std::span<const std::byte> data,Write&& write_fn){
        if(data.size()>remaining())return {NativeIoStatus::limit,0};
        used_+=data.size();
        auto r=write_fn(data);
        if(r.bytes>data.size())return {NativeIoStatus::io_error,0};
        return r;
    }
};
} // namespace mssv
