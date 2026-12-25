// Native equivalent of the generic TSLib Opus wrappers.
// Calls the linked libopus public API directly; no managed loader.
// Independent implementation using the libopus API.
#pragma once
#include <opus.h>
#include <array>
#include <algorithm>
#include <cstdint>
#include <limits>
#include <memory>
#include <optional>
#include <span>
#include <string_view>
namespace mssv::audio {
enum class OpusApplication:int {voip=OPUS_APPLICATION_VOIP,audio=OPUS_APPLICATION_AUDIO,
    restricted_low_latency=OPUS_APPLICATION_RESTRICTED_LOWDELAY};
enum class OpusError:int {ok=OPUS_OK,bad_argument=OPUS_BAD_ARG,buffer_too_small=OPUS_BUFFER_TOO_SMALL,
    internal_error=OPUS_INTERNAL_ERROR,invalid_packet=OPUS_INVALID_PACKET,unimplemented=OPUS_UNIMPLEMENTED,
    invalid_state=OPUS_INVALID_STATE,allocation_failure=OPUS_ALLOC_FAIL};
inline std::string_view opus_version()noexcept{auto p=opus_get_version_string();return p?std::string_view(p):std::string_view{};}
inline constexpr bool opus_format(int rate,int channels)noexcept{
    return (channels==1||channels==2)&&(rate==8000||rate==12000||rate==16000||rate==24000||rate==48000);
}
// Native aligned PCM samples; byte-oriented callers use the LE16 stream
// API. The public codec supports all libopus sample rates and valid frame
// sizes. No allocation during an encode or decode call.
class OpusEncoderHandle {
    std::unique_ptr<::OpusEncoder,decltype(&opus_encoder_destroy)> codec_{nullptr,&opus_encoder_destroy};
    int rate_,channels_;
    OpusApplication application_;
public:
    OpusEncoderHandle(int rate,int channels,OpusApplication application)noexcept:rate_(rate),channels_(channels),application_(application){
        if(!opus_format(rate,channels))return;
        int error=OPUS_OK;
        codec_.reset(opus_encoder_create(rate,channels,static_cast<int>(application),&error));
        if(error!=OPUS_OK)codec_.reset();
    }
    bool valid()const noexcept{return static_cast<bool>(codec_);}
    int sample_rate()const noexcept{return rate_;}
    int channels()const noexcept{return channels_;}
    OpusApplication application()const noexcept{return application_;}
    std::size_t frame_count(std::size_t bytes)const noexcept{return valid()?bytes/(2u*static_cast<unsigned>(channels_)):0;}
    std::optional<std::size_t> frame_byte_count(std::size_t frames)const noexcept{
        if(!valid()||frames>std::numeric_limits<std::size_t>::max()/(2u*static_cast<unsigned>(channels_)))return {};
        return frames*2u*static_cast<unsigned>(channels_);
    }
    std::optional<int> bitrate()const noexcept{
        int v=0;if(!valid()||opus_encoder_ctl(codec_.get(),OPUS_GET_BITRATE(&v))!=OPUS_OK)return {};return v;
    }
    bool set_bitrate(int v)noexcept{return valid()&&opus_encoder_ctl(codec_.get(),OPUS_SET_BITRATE(v))==OPUS_OK;}
    std::optional<bool> fec()const noexcept{
        int v=0;if(!valid()||opus_encoder_ctl(codec_.get(),OPUS_GET_INBAND_FEC(&v))!=OPUS_OK)return {};return v!=0;
    }
    bool set_fec(bool v)noexcept{return valid()&&opus_encoder_ctl(codec_.get(),OPUS_SET_INBAND_FEC(v?1:0))==OPUS_OK;}
    int encode(std::span<const opus_int16> pcm,std::span<unsigned char> output)noexcept{
        if(!valid())return OPUS_INVALID_STATE;
        if(pcm.empty()||pcm.size()%static_cast<unsigned>(channels_)||output.empty())return OPUS_BAD_ARG;
        auto frames=pcm.size()/static_cast<unsigned>(channels_);
        if(frames>static_cast<std::size_t>(rate_)*120u/1000u||
            output.size()>static_cast<std::size_t>(std::numeric_limits<opus_int32>::max()))return OPUS_BAD_ARG;
        // libopus validates supported frame sizes for the selected mode.
        return opus_encode(codec_.get(),pcm.data(),static_cast<int>(frames),output.data(),static_cast<opus_int32>(output.size()));
    }
};
class OpusDecoderHandle {
    std::unique_ptr<::OpusDecoder,decltype(&opus_decoder_destroy)> codec_{nullptr,&opus_decoder_destroy};
    int rate_,channels_;
    bool fec_=false;
public:
    OpusDecoderHandle(int rate,int channels)noexcept:rate_(rate),channels_(channels){
        if(!opus_format(rate,channels))return;
        int error=OPUS_OK;codec_.reset(opus_decoder_create(rate,channels,&error));
        if(error!=OPUS_OK)codec_.reset();
    }
    bool valid()const noexcept{return static_cast<bool>(codec_);}
    int sample_rate()const noexcept{return rate_;}
    int channels()const noexcept{return channels_;}
    std::size_t frame_count(std::size_t bytes)const noexcept{return valid()?bytes/(2u*static_cast<unsigned>(channels_)):0;}
    bool fec()const noexcept{return fec_;}
    void set_fec(bool v)noexcept{fec_=v;} // legacy property; Decode does not request FEC
    // Return number of PCM samples, including channels, not bytes.
    int decode(std::span<const unsigned char> packet,std::span<opus_int16> pcm)noexcept{
        if(!valid())return OPUS_INVALID_STATE;
        if(packet.empty())return 0;
        auto frames=std::min(pcm.size()/static_cast<unsigned>(channels_),static_cast<std::size_t>(rate_)*120u/1000u);
        if(!frames||packet.size()>static_cast<std::size_t>(std::numeric_limits<opus_int32>::max()))return OPUS_BAD_ARG;
        auto n=opus_decode(codec_.get(),packet.data(),static_cast<opus_int32>(packet.size()),pcm.data(),static_cast<int>(frames),0);
        return n<0?n:n*channels_;
    }
};
}
