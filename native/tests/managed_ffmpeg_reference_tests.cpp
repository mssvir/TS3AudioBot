// Licensed under OSL-3.0. Source-only managed FFmpeg argument fixtures.
#include "mssv/native_ffmpeg_arguments.h"
#include "mssv/native_ffmpeg_producer_policy.h"
#include <cassert>
#include <array>
using namespace mssv::audio;
void literal_arguments(){
    const std::string url=R"(https://example.invalid/a b?q="x"&v=1)";
    const FfmpegArgs expected{"-hide_banner","-nostats","-threads","1","-i",url,
        "-ac","2","-ar","48000","-f","s16le","-acodec","pcm_s16le","pipe:1"};
    assert(ffmpeg_url_args(url,0)==expected);
    const FfmpegArgs seek{"-ss","01:02:03.456","-hide_banner","-nostats","-threads","1","-i","input",
        "-ac","2","-ar","48000","-f","s16le","-acodec","pcm_s16le","pipe:1","-ss","01:02:03.456"};
    assert(ffmpeg_url_args("input",3723456)==seek);
    assert(ffmpeg_url_args("pipe:0",0)==ffmpeg_icy_args());
}
void hls_arguments(){
    const std::string url="https://example.invalid/a b.m3u8?x=1&y=2";
    const FfmpegArgs options{"-rw_timeout","1000"};
    auto args=ffmpeg_hls_args(url,0,"/tmp/test cookies",options);
    assert(args);
    auto index=[&](std::string_view flag){
        return static_cast<std::size_t>(std::find(args->begin(),args->end(),flag)-args->begin());
    };
    auto value=[&](std::string_view flag)->const std::string&{
        auto i=index(flag);assert(i+1<args->size());return args->at(i+1);
    };
    assert(value("-http_persistent")=="0"&&value("-multiple_requests")=="0");
    assert(value("-live_start_index")=="0"&&value("-cookies")=="/tmp/test cookies");
    assert(value("-i")==url&&value("-ss")=="00:00:00.000");
    assert(index("-ss")>index("-i")&&index("-rw_timeout")<index("-i"));
    assert(value("-headers").find("\r\nReferer: ")!=std::string::npos&&args->back()=="pipe:1");
    args=ffmpeg_hls_args("input.m3u8",12500,{});
    assert(args&&index("-live_start_index")==args->size()&&index("-cookies")==args->size());
    assert(value("-ss")=="00:00:12.500"&&index("-ss")>index("-i"));
    auto parsed=ffmpeg_parse_hls_options(R"(-user_agent "test agent" -rw_timeout 1000)");
    const FfmpegArgs expected{"-user_agent","test agent","-rw_timeout","1000"};
    assert(parsed==expected);
    for(auto invalid:{R"(-x "unclosed)","-x one;two","-x ../path"})
        assert(!ffmpeg_parse_hls_options(invalid));
}
void session_validation(){
    assert(!ffmpeg_valid_argv("ffmpeg",{}));
    assert(!ffmpeg_valid_argv("/bin/cat",FfmpegArgs{std::string("a\0b",3)}));
    assert(!ffmpeg_valid_argv("/bin/cat",FfmpegArgs{std::string(65536,'x')}));
    assert(!ffmpeg_valid_argv("/bin/cat",FfmpegArgs(257)));
    assert(ffmpeg_valid_argv("/bin/cat",FfmpegArgs{"a b","a\"b","صوت"}));
    assert(ffmpeg_session_limit({})==32);
    for(auto n:{1u,32u,128u,256u})assert(ffmpeg_session_limit(std::to_string(n))==n);
    for(auto invalid:{"","0","257","-1","1.5","bad","9999999999999"})
        assert(!ffmpeg_session_limit(invalid));
}
void producer_policy(){
    using P=FfmpegProducerPolicy;
    P::Track h{"http://example.invalid/input.m3u8",P::Kind::hls,1000,60000,false,false,0};
    assert(P::classify(h.url,false)==P::Kind::hls&&P::seekable(h));
    assert(P::empty(h,true,true)==P::End::finished);
    assert(P::empty(h,false,true)==P::End::ignore&&P::empty(h,true,false)==P::End::ignore);
    P::Track u{"http://example.invalid/input",P::Kind::url,1000,60000,false,false,0};
    assert(P::empty(u,true,true)==P::End::reconnect);
    u.tried_reconnect=true;
    assert(P::empty(u,true,true)==P::End::finished);
    P::received_pcm(u);
    assert(P::empty(u,true,true)==P::End::reconnect);
    P::Track i{"http://example.invalid/radio",P::Kind::icy,0,{},false,false,0};
    assert(!P::seekable(i)&&P::arguments(i)==ffmpeg_icy_args()&&P::empty(i,true,true)==P::End::reconnect);
    P::observe_position(h,3000);P::observe_position(h,1000);assert(h.position_jump);
}
int main(){literal_arguments();hls_arguments();session_validation();producer_policy();}
