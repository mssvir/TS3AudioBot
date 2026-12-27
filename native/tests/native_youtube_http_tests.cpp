// Licensed under OSL-3.0. Offline native YouTube asset and custody fixtures.
#include "mssv/native_youtube_http.h"
#include "mssv/native_ytdl_backend.h"
#include <cassert>
#include <cstring>

using namespace mssv;
using namespace mssv::audio;
using namespace std::chrono_literals;

int main(){
    using Http=NativeYoutubeHttp;
    using E=NativeWebError;
    using R=NativeResolveError;
    constexpr auto audio_url=u"https://r1.googlevideo.com/videoplayback?sig=fixture%2Fprivate&expire=4102444800";
    constexpr auto image_url=u"https://i.ytimg.com/vi/abcdefghijk/mqdefault.jpg";
    const std::string audio_bytes("\x00\x00\x00\x10" "ftypM4A fixture!",16);
    const std::string webm("\x1a\x45\xdf\xa3" "data",8);
    const std::string jpg("\xff\xd8\xff" "fixture" "\xff\xd9",12);
    const std::array<Http::Pin,4> pins{{{"r1.googlevideo.com","93.184.216.34"},{"i.ytimg.com","93.184.216.35"},
        {"manifest.googlevideo.com","93.184.216.36"},{"r3.googlevideo.com","93.184.216.37"}}};
    auto http=Http::admit(pins);assert(http);
    // Proxy configuration must not relax host or destination admission.
    auto routed=Http::admit(pins,10809);assert(routed&&routed->admitted_audio_uri(audio_url));
    assert(!routed->admitted_audio_uri(u"https://r2.googlevideo.com/videoplayback?sig=fixture"));
    assert(curl_global_init(CURL_GLOBAL_DEFAULT)==CURLE_OK);
    NativeWebRequest blocked{};blocked.url="https://r1.googlevideo.com/videoplayback?sig=fixture";
    const NativeWebWrapper::Resolve local=[](auto,auto,auto){return std::optional<std::string>{"127.0.0.1"};};
    assert(NativeWebWrapper::send_via_loopback_connect(blocked,local,nullptr,10809).error==E::denied); // redirects forbidden
    blocked.max_redirects=0;
    assert(NativeWebWrapper::send_via_loopback_connect(blocked,local,nullptr,10809).error==E::denied); // no private CONNECT target
    assert(NativeWebWrapper::send_via_loopback_connect(blocked,local,nullptr,0).error==E::denied);
    curl_global_cleanup();
    for(auto invalid:{"127.0.0.1","10.0.0.1","169.254.169.254","100.64.0.1","192.168.1.1","::1"}){
        auto bad=pins;bad[0].ipv4=invalid;assert(!Http::admit(bad));
    }
    auto bad=pins;bad[0].host="googlevideo.com.evil";assert(!Http::admit(bad));
    bad=pins;bad[0]=bad[1];assert(!Http::admit(bad));
    assert(!Http::admit(std::span<const Http::Pin>{}));
    std::stop_source stop;bool allowed=true;
    NativeResolveContext c{stop.get_token(),Http::Clock::now()+3s,[&](auto){return allowed;}};
    unsigned calls=0;
    NativeWebResponse reply{E::none,200,audio_bytes,"audio/mp4"};
    const Http::Fetch fetch=[&](const auto& req,const auto& resolve,const auto* cancel){
        ++calls;
        assert(req.max_redirects==0&&req.capture_redirect&&req.headers.empty()&&req.body.empty()&&req.method=="GET"&&req.timeout_ms>0&&cancel&&!cancel->load());
        if(req.url.starts_with("https://r1.googlevideo.com/")){
            assert(req.url==*native_utf16_to_utf8(audio_url)&&req.max_body==Http::max_audio);
            assert(resolve("r1.googlevideo.com",443,"https")==pins[0].ipv4);
            assert(!resolve("i.ytimg.com",443,"https"));
        }else{
            assert(req.url==*native_utf16_to_utf8(image_url)&&req.max_body==Http::max_thumbnail);
            assert(resolve("i.ytimg.com",443,"https")==pins[1].ipv4);
        }
        assert(!resolve("localhost",443,"https")&&!resolve("r1.googlevideo.com",80,"https")&&
            !resolve("r1.googlevideo.com",443,"http"));
        return reply;
    };
    for(auto invalid:{u"https://127.0.0.1/videoplayback?sig=x",u"https://r2.googlevideo.com/videoplayback?sig=x",
        u"https://r1.googlevideo.com.evil/videoplayback?sig=x",u"https://r1.googlevideo.com@evil/videoplayback?x",
        u"https://r1.googlevideo.com:443/videoplayback?x",u"http://r1.googlevideo.com/videoplayback?x",
        u"https://r1.googlevideo.com/videoplayback?x#fragment",u"https://r1.googlevideo.com/other?x",
        u"https://r1.googlevideo.com/videoplayback?expire=1",u"https://r1.googlevideo.com/videoplayback?expire=invalid",
        u"https://r1.googlevideo.com/videoplayback?expire=4102444800&expire=4102444800"})
        assert(http->prepare_audio(c,invalid,fetch).error==E::denied&&calls==0);
    auto result=http->prepare_audio(c,audio_url,fetch);
    assert(result.ok()&&result.format==FfmpegFileFormat::m4a&&calls==1);
    const auto seals=fcntl(result.input.get(),F_GET_SEALS);
    assert(seals>=0&&(seals&(F_SEAL_WRITE|F_SEAL_GROW|F_SEAL_SHRINK|F_SEAL_SEAL))==
        (F_SEAL_WRITE|F_SEAL_GROW|F_SEAL_SHRINK|F_SEAL_SEAL));
    assert((fcntl(result.input.get(),F_GETFL)&O_ACCMODE)==O_RDONLY&&(fcntl(result.input.get(),F_GETFD)&FD_CLOEXEC));
    std::array<char,32> bytes{};
    auto n=read(result.input.get(),bytes.data(),bytes.size());
    assert(n==static_cast<ssize_t>(audio_bytes.size())&&std::string_view(bytes.data(),static_cast<std::size_t>(n))==audio_bytes);
    auto args=ffmpeg_file_pipe_args(result.format);assert(args&&std::ranges::find(*args,"mov")!=args->end()&&
        std::ranges::find(*args,"pipe:0")!=args->end()&&std::ranges::find(*args,"-protocol_whitelist")!=args->end());
    result.input.reset();
    reply={E::none,200,webm,"audio/webm"};
    result=http->prepare_audio(c,audio_url,fetch);assert(result.ok()&&result.format==FfmpegFileFormat::webm);
    args=ffmpeg_file_pipe_args(result.format);assert(args&&std::ranges::find(*args,"matroska")!=args->end());
    result.input.reset();
    reply={E::none,200,audio_bytes,"Video/MP4"};
    result=http->prepare_audio(c,audio_url,fetch);assert(result.ok()&&result.format==FfmpegFileFormat::m4a);
    reply.content_type="video/3gpp";result=http->prepare_audio(c,audio_url,fetch);assert(result.ok()&&result.format==FfmpegFileFormat::m4a);
    reply={E::none,200,webm,"video/webm"};result=http->prepare_audio(c,audio_url,fetch);assert(result.ok()&&result.format==FfmpegFileFormat::webm);
    const std::string flv("FLV\x01\x05\x00\x00\x00\x09\x00\x00\x00\x00",13);
    reply={E::none,200,flv,"video/x-flv"};result=http->prepare_audio(c,audio_url,fetch);assert(result.ok()&&result.format==FfmpegFileFormat::flv);
    args=ffmpeg_file_pipe_args(result.format);assert(args&&std::ranges::find(*args,"flv")!=args->end()&&std::ranges::find(*args,"-vn")!=args->end());
    reply.body[4]=1;assert(http->prepare_audio(c,audio_url,fetch).error==E::invalid);
    result.input.reset();
    reply.content_type="text/html";assert(http->prepare_audio(c,audio_url,fetch).error==E::invalid);
    reply={E::none,206,audio_bytes,"audio/mp4"};assert(http->prepare_audio(c,audio_url,fetch).error==E::status);
    reply={E::redirect,302};assert(http->prepare_audio(c,audio_url,fetch).error==E::redirect);
    std::string location="https://r3.googlevideo.com/videoplayback?sig=redirected&expire=4102444800";
    unsigned hops=0;bool loop=false;
    const Http::Fetch redirects=[&](const auto& req,const auto& resolve,const auto*){
        assert(req.max_redirects==0&&req.capture_redirect&&req.headers.empty());++hops;
        if(req.url==*native_utf16_to_utf8(audio_url)){
            assert(resolve(pins[0].host,443,"https")==pins[0].ipv4&&!resolve(pins[3].host,443,"https"));
            return NativeWebResponse{E::redirect,302,{},{},location};
        }
        assert(req.url==location&&resolve(pins[3].host,443,"https")==pins[3].ipv4&&!resolve(pins[0].host,443,"https"));
        if(loop)return NativeWebResponse{E::redirect,302,{},{},*native_utf16_to_utf8(audio_url)};
        return NativeWebResponse{E::none,200,audio_bytes,"audio/mp4"};
    };
    result=http->prepare_audio(c,audio_url,redirects);assert(result.ok()&&hops==2);
    hops=0;loop=true;assert(http->prepare_audio(c,audio_url,redirects).error==E::redirect&&hops==2);
    loop=false;
    for(auto invalid:{"https://r2.googlevideo.com/videoplayback?sig=x","https://127.0.0.1/videoplayback?sig=x",
        "https://r3.googlevideo.com:443/videoplayback?sig=x","http://r3.googlevideo.com/videoplayback?sig=x",
        "https://r3.googlevideo.com/videoplayback?expire=1","https://i.ytimg.com/vi/abcdefghijk/mqdefault.jpg"}){
        location=invalid;hops=0;assert(http->prepare_audio(c,audio_url,redirects).error==E::redirect&&hops==1);
    }
    hops=0;
    auto chain=http->prepare_audio(c,audio_url,[&](const auto&,const auto&,const auto*){
        return NativeWebResponse{E::redirect,302,{},{},"https://r3.googlevideo.com/videoplayback?sig="+std::to_string(++hops)};
    });
    assert(chain.error==E::redirect&&hops==3);
    reply={E::none,200,std::string(Http::max_audio+1,'x'),"audio/mp4"};
    assert(http->prepare_audio(c,audio_url,fetch).error==E::too_large);
    unsigned images=0;const NativeResolver::ThumbnailConsumer consumer=[&](auto payload){
        ++images;return payload.size()==jpg.size()&&std::memcmp(payload.data(),jpg.data(),jpg.size())==0;
    };
    reply={E::none,200,jpg,"image/jpeg"};
    assert(http->thumbnail(c,image_url,consumer,fetch)==R::none&&images==1);
    assert(http->thumbnail(c,u"https://i.ytimg.com/vi/../mqdefault.jpg",consumer,fetch)==R::rejected&&images==1);
    reply.body="not a JPEG";assert(http->thumbnail(c,image_url,consumer,fetch)==R::provider_error&&images==1);
    reply={E::none,200,std::string(Http::max_thumbnail+1,'x'),"image/jpeg"};
    assert(http->thumbnail(c,image_url,consumer,fetch)==R::rejected&&images==1);
    // Actual provider thumbnail registration, with only the HTTP transport
    // substituted by the offline fixture. No extractor process is used.
    NativeYtdlMetadataBackend backend("/trusted/yt-dlp",[](const auto&,auto,auto){return NativeYtdlCapture{};},
        [&](const auto& context,auto uri,const auto& receive){return http->thumbnail(context,uri,receive,fetch);});
    NativeResourceResolver registry;assert(backend.register_with(registry));registry.seal();
    NativePlayResource resource{};resource.resource={u"abcdefghijk",{},u"youtube",{}};
    reply={E::none,200,jpg,"image/jpeg"};
    assert(registry.thumbnail(c,resource,consumer)==R::none&&images==2);
    NativeYtdlMetadataBackend audio_backend("/trusted/yt-dlp",[](const auto& invocation,auto,auto){
        assert(invocation.arguments.back()=="https://www.youtube.com/watch?v=abcdefghijk");
        return NativeYtdlCapture{NativeYtdlStatus::ok,
            R"({"id":"abcdefghijk","extractor":"youtube","title":"Track","formats":[{"vcodec":"none","acodec":"opus","url":"https://r2.googlevideo.com/videoplayback?sig=not-pinned","ext":"webm","abr":320},{"vcodec":"none","acodec":"opus","url":"https://r1.googlevideo.com/videoplayback?sig=fixture%2Fprivate&expire=4102444800","ext":"webm","abr":128}]})"};
    },{},[http](auto uri){return http->admitted_audio_uri(uri);});
    reply={E::none,200,webm,"audio/webm"};
    auto resolved=http->resolve_audio(audio_backend,c,resource.resource,fetch);
    assert(resolved.ok()&&resolved.media.format==FfmpegFileFormat::webm&&
        resolved.resource.resource_id==resource.resource.resource_id&&resolved.song_info&&
        resolved.resource.title==u"Track");
    resolved.media.input.reset();
    auto prepare=Http::playback_prepare(http,audio_backend,resource.resource,c.admit,fetch);
    assert(prepare);
    auto file=prepare(c.stop,c.deadline);
    assert(file.input&&file.format==FfmpegFileFormat::webm&&file.error==0);
    file.input.reset();
    // The entire finite playlist is admitted before any segment GET. Each
    // individual request receives only its own HTTPS endpoint pin.
    constexpr auto manifest_url=u"https://manifest.googlevideo.com/api/manifest/hls_playlist/expire/4102444800/id/fixture";
    const std::string first_segment="https://r1.googlevideo.com/videoplayback/expire/4102444800/id/fixture/sq/0";
    const std::string relative_segment="/videoplayback/expire/4102444800/id/fixture/sq/1";
    const std::string header="#EXTM3U\n#EXT-X-VERSION:3\n#EXT-X-TARGETDURATION:5\n#EXT-X-INDEPENDENT-SEGMENTS\n";
    const std::string first=header+"#EXTINF:4.123456,\n"+first_segment+"\n";
    const std::string valid_manifest=first+"#EXTINF:4.000001,\n"+relative_segment+"\n#EXT-X-ENDLIST\n";
    std::string manifest=valid_manifest,packet(188,'\0');packet[0]=0x47;
    unsigned hls_calls=0;
    const Http::Fetch hls_fetch=[&](const auto& req,const auto& resolve,const auto*){
        ++hls_calls;
        assert(req.max_redirects==0&&req.headers.empty()&&req.method=="GET");
        assert(!resolve("localhost",443,"https")&&!resolve("r1.googlevideo.com",80,"https"));
        if(req.url==*native_utf16_to_utf8(manifest_url)){
            assert(hls_calls==1&&req.max_body==NativeHlsMedia::manifest_limit);
            assert(resolve(pins[2].host,443,"https")==pins[2].ipv4&&!resolve(pins[0].host,443,"https"));
            return NativeWebResponse{E::none,200,manifest,"application/vnd.apple.mpegURL"};
        }
        if(req.url==first_segment){
            assert(hls_calls==2&&resolve(pins[0].host,443,"https")==pins[0].ipv4&&!resolve(pins[2].host,443,"https"));
        }else{
            assert(req.url=="https://manifest.googlevideo.com"+relative_segment&&hls_calls==3);
            assert(resolve(pins[2].host,443,"https")==pins[2].ipv4&&!resolve(pins[0].host,443,"https"));
        }
        assert(req.max_body==2*1024*1024);
        return NativeWebResponse{E::none,200,packet,"video/MP2T"};
    };
    c.deadline=Http::Clock::now()+3s;
    assert(http->admitted_audio_uri(manifest_url));
    assert(!http->admitted_audio_uri(*native_utf8_to_utf16(first_segment))&&http->admitted_uri(*native_utf8_to_utf16(first_segment)));
    auto hls=http->prepare_audio(c,manifest_url,hls_fetch);
    assert(hls.ok()&&hls.format==FfmpegFileFormat::mpegts&&hls_calls==3);
    assert((fcntl(hls.input.get(),F_GETFL)&O_ACCMODE)==O_RDONLY);
    assert((fcntl(hls.input.get(),F_GET_SEALS)&seals)==seals);
    std::array<char,376> ts{};
    assert(read(hls.input.get(),ts.data(),ts.size())==static_cast<ssize_t>(ts.size()));
    assert(std::string_view(ts.data(),ts.size())==packet+packet);
    args=ffmpeg_file_pipe_args(hls.format);
    assert(args&&std::ranges::find(*args,"mpegts")!=args->end()&&std::ranges::find(*args,"pipe:0")!=args->end());
    for(auto invalid:{"https://127.0.0.1/videoplayback?sig=x","https://r2.googlevideo.com/videoplayback?sig=x",
        "https://r1.googlevideo.com:443/videoplayback?sig=x","//r1.googlevideo.com/videoplayback?sig=x",
        "/videoplayback/%2e%2e/other","/videoplayback/../other","/videoplayback/expire/1/sq/1",
        "/videoplayback/expire/4102444800/sq/1?expire=4102444800"}){
        manifest=first+"#EXTINF:4,\n"+invalid+"\n#EXT-X-ENDLIST\n";hls_calls=0;
        hls=http->prepare_audio(c,manifest_url,hls_fetch);
        assert(!hls.ok()&&hls.error==E::invalid&&hls_calls==1);
    }
    for(auto tag:{"#EXT-X-KEY:METHOD=AES-128,URI=\"https://example.test/key\"\n","#EXT-X-DISCONTINUITY\n",
        "#EXT-X-MAP:URI=\"init.mp4\"\n"}){
        manifest=header+tag+"#EXTINF:4,\n"+first_segment+"\n#EXT-X-ENDLIST\n";hls_calls=0;
        assert(http->prepare_audio(c,manifest_url,hls_fetch).error==E::invalid&&hls_calls==1);
    }
    NativeYtdlMetadataBackend hls_backend("/trusted/yt-dlp",[](const auto&,auto,auto){
        return NativeYtdlCapture{NativeYtdlStatus::ok,
            R"({"id":"abcdefghijk","extractor":"youtube","formats":[{"vcodec":"none","acodec":"mp4a.40.2","url":"https://manifest.googlevideo.com/api/manifest/hls_playlist/expire/4102444800/id/fixture","ext":"mp4"}]})"};
    },{},[http](auto uri){return http->admitted_audio_uri(uri);});
    manifest=valid_manifest;hls_calls=0;
    auto hls_resolved=http->resolve_audio(hls_backend,c,resource.resource,hls_fetch);
    assert(hls_resolved.ok()&&hls_resolved.media.format==FfmpegFileFormat::mpegts&&hls_calls==3);
    unsigned metadata_calls=0,direct_calls=0;
    NativeYtdlMetadataBackend fallback_backend("/trusted/yt-dlp",[&](const auto&,auto,auto){
        ++metadata_calls;
        return NativeYtdlCapture{NativeYtdlStatus::ok,
            R"({"id":"abcdefghijk","extractor":"youtube","formats":[{"vcodec":"none","acodec":"opus","url":"https://r1.googlevideo.com/videoplayback?sig=fixture%2Fprivate&expire=4102444800","ext":"webm","abr":128},{"vcodec":"none","acodec":"mp4a.40.2","url":"https://manifest.googlevideo.com/api/manifest/hls_playlist/expire/4102444800/id/fixture","ext":"mp4"}]})"};
    },{},[http](auto uri){return http->admitted_audio_uri(uri);});
    auto direct_failure=E::status;hls_calls=0;
    const Http::Fetch fallback_fetch=[&](const auto& req,const auto& resolve,const auto* cancel){
        if(req.url==*native_utf16_to_utf8(audio_url)){
            ++direct_calls;assert(resolve(pins[0].host,443,"https")==pins[0].ipv4);
            return NativeWebResponse{direct_failure,503};
        }
        return hls_fetch(req,resolve,cancel);
    };
    auto fallback=http->resolve_audio(fallback_backend,c,resource.resource,fallback_fetch);
    assert(fallback.ok()&&fallback.media.format==FfmpegFileFormat::mpegts&&metadata_calls==1&&direct_calls==1&&hls_calls==3);
    direct_failure=E::redirect;hls_calls=0;
    fallback=http->resolve_audio(fallback_backend,c,resource.resource,fallback_fetch);
    assert(!fallback.ok()&&fallback.error==R::rejected&&metadata_calls==2&&direct_calls==2&&hls_calls==0);
    allowed=false;const auto before=calls;
    assert(http->prepare_audio(c,audio_url,fetch).error==E::denied&&calls==before);
    allowed=true;std::stop_source during;c.stop=during.get_token();
    auto cancelled=http->prepare_audio(c,audio_url,[&](const auto&,const auto&,const auto* cancel){
        during.request_stop();assert(cancel->load());return NativeWebResponse{E::none,200,audio_bytes,"audio/mp4"};
    });
    assert(cancelled.error==E::cancelled&&!cancelled.input);
    stop.request_stop();c.stop=stop.get_token();
    assert(http->thumbnail(c,image_url,consumer,fetch)==R::cancelled&&images==2);
    file=prepare(c.stop,c.deadline);assert(!file.input&&file.error==ECANCELED);
}
