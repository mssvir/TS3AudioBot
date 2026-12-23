// Licensed under the Open Software License v. 3.0.
#ifndef MSSV_PCM_MANAGED_MIXDOWN_H
#define MSSV_PCM_MANAGED_MIXDOWN_H

#include "mssv/pcm_client_mixer.h"

namespace mssv {
// Opt-in compatibility policy for valid stereo LE16 PCM: ClientMixdown
// accepts a prefix fitting its 32768-byte sender buffer; PassiveMergePipe
// caps a read at 4096 bytes when multiple producers are registered.
// Keep the original strict mixer unchanged. Do not reproduce malformed
// frame or output-offset bugs, unbounded sender growth, or silent loss.
// One serialized owner; no thread safety or application wiring implied.
template<std::size_t Senders=8>
class PcmManagedMixdown final {
public:
    static constexpr std::size_t sender_bytes=32768, multi_read_bytes=4096;
    using Mixer=PcmClientMixer<Senders,sender_bytes/4>;
    using Input=typename Mixer::Input;
    struct WriteResult {Input status;std::size_t accepted_bytes;};
    [[nodiscard]] std::size_t size() const noexcept {return mixer_.size();}
    [[nodiscard]] WriteResult write(std::uint16_t sender,std::span<const std::uint8_t> pcm) noexcept
    {
        if(!sender||pcm.empty()||pcm.size()%4)return {Input::invalid,0};
        const auto free=mixer_.remaining_frames(sender);
        if(!free)return {Input::capacity,0};
        const auto take=std::min(pcm.size(),*free*4);
        if(!take)return {Input::full,0};
        const auto status=mixer_.push(sender,pcm.first(take));
        return {status,status==Input::accepted?take:0};
    }
    [[nodiscard]] std::optional<std::size_t> read(std::span<std::uint8_t> buffer,
        std::size_t offset,std::size_t length) noexcept
    {
        if(offset>buffer.size()||length>buffer.size()-offset||offset%4||length%4)
            return std::nullopt;
        const auto limit=mixer_.size()>1?multi_read_bytes:sender_bytes;
        return mixer_.pull(buffer.subspan(offset,std::min(length,limit)));
    }
    [[nodiscard]] bool remove(std::uint16_t sender) noexcept {return mixer_.remove(sender);}
    void reset() noexcept {mixer_.reset();}
private:
    Mixer mixer_;
};
} // namespace mssv
#endif
