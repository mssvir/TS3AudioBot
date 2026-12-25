// Licensed under the Open Software License v. 3.0.
// Fragment markers follow TSLib/Full/PacketHandler.cs TryGetCommand.
#ifndef MSSV_TS_COMMAND_ASSEMBLY_H
#define MSSV_TS_COMMAND_ASSEMBLY_H
#include "mssv/ts_receive_window.h"
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

namespace mssv::ts {
// One command lane per instance. Accept only authenticated/decrypted
// fragments whose generation has been independently verified by the caller.
// The first and last fragments carry Fragmented; middle fragments do not.
// The first packet's flags/header survive reassembly as in managed TSLib.
struct CommandFragment {
    Header header{};
    std::uint32_t generation = 0;
    std::size_t size = 0;
    std::array<std::uint8_t, normal_outgoing_limit - mac_size - 3> data{};
};
class CommandAssembly final {
public:
    static constexpr std::size_t window_size = 128;
    static constexpr std::size_t fragment_capacity = normal_outgoing_limit - mac_size - 3;
    static constexpr std::size_t message_capacity = window_size * fragment_capacity;
    using Fragment = CommandFragment;
    using Queue = CommandReceiveQueue<Fragment, window_size>;
    enum class Input { accepted, duplicate, old, outside, invalid, exhausted };
    struct Received { Input state; bool ack; };
    enum class Output { wait, ready, insufficient_space, failed };
    struct Message {
        Output state;
        Header header{};
        std::uint32_t generation = 0;
        std::size_t size = 0;
        bool compressed = false;
    };

    explicit CommandAssembly(Type lane) noexcept : lane_(lane) {}
    [[nodiscard]] const ReceiveWindow<window_size>& window() const noexcept { return queue_.window(); }
    [[nodiscard]] std::size_t occupied() const noexcept { return queue_.occupied(); }
    [[nodiscard]] Received insert(const Header& header, std::uint32_t generation,
                                  std::span<const std::uint8_t> payload) noexcept
    {
        if ((lane_ != Type::command && lane_ != Type::command_low) ||
            header.type != lane_ || (header.flags & 0x0f) != 0 || header.has(Flag::unencrypted) ||
            payload.size() > fragment_capacity)
            return {Input::invalid, false};
        const auto candidate = queue_.window().candidate_generation(header.packet_id);
        if (!candidate) return {Input::exhausted, false};
        if (*candidate != generation) return {Input::invalid, false};
        const auto status = queue_.classify(header.packet_id);
        if (status == Queue::Status::old) return {Input::old, true};
        if (status == Queue::Status::duplicate) return {Input::duplicate, true};
        if (status == Queue::Status::outside) return {Input::outside, false};
        if (status == Queue::Status::exhausted) return {Input::exhausted, false};
        Fragment packet{};
        packet.header = header;
        packet.generation = generation;
        packet.size = payload.size();
        std::copy(payload.begin(), payload.end(), packet.data.begin());
        return queue_.insert(header.packet_id, packet) == Queue::Status::accepted
            ? Received{Input::accepted, true} : Received{Input::invalid, false};
    }
    // A complete contiguous message, or an irrecoverably full lane,
    // needs owner attention. A hole or unfinished prefix must not spin.
    [[nodiscard]] bool actionable() const noexcept
    {
        for(std::size_t i=0;i<queue_.count();++i){
            const auto* f=queue_.peek(i);
            if(!f)break;
            if((i==0&&!f->header.has(Flag::fragmented))||
                (i!=0&&f->header.has(Flag::fragmented)))return true;
        }
        return queue_.occupied()==window_size;
    }
    // Scan only contiguous items, then copy and consume atomically with
    // respect to an insufficient caller buffer. No allocation, no I/O.
    [[nodiscard]] Message take(std::span<std::uint8_t> output) noexcept
    {
        const auto* first = queue_.peek(0);
        if (!first) return {Output::wait};
        const auto first_header = first->header;
        const auto generation = first->generation;
        const bool compressed = first_header.has(Flag::compressed);
        std::size_t total = 0, count = 0;
        bool complete = false;
        for (std::size_t i = 0; i < queue_.count(); ++i) {
            const auto* fragment = queue_.peek(i);
            if (!fragment) break;
            total += fragment->size;
            ++count;
            if ((i == 0 && !fragment->header.has(Flag::fragmented)) ||
                (i != 0 && fragment->header.has(Flag::fragmented))) {
                complete = true;
                break;
            }
        }
        if (!complete) {
            // All window slots occupied and no end marker: no future packet
            // can complete this message. Caller must reset/close the lane.
            return {queue_.occupied() == window_size ? Output::failed : Output::wait};
        }
        if (output.size() < total)
            return {Output::insufficient_space, first_header, generation, total, compressed};
        // Check the final advance before mutating; generation exhaustion
        // is fatal, not permission to partially consume a message.
        auto candidate = queue_.window();
        if (!candidate.advance(static_cast<std::uint32_t>(count))) return {Output::failed};
        std::size_t offset = 0;
        Fragment fragment{};
        for (std::size_t i = 0; i < count; ++i) {
            if (!queue_.pop(fragment)) return {Output::failed};
            if (fragment.size != 0)
                std::copy_n(fragment.data.begin(), fragment.size, output.begin() + offset);
            offset += fragment.size;
        }
        return {Output::ready, first_header, generation, total, compressed};
    }
    [[nodiscard]] bool skip_initial(std::uint16_t count=1) noexcept
    {return lane_==Type::command&&queue_.skip_initial(count);}
    void reset() noexcept { queue_.reset(); }
private:
    Type lane_;
    Queue queue_;
};
} // namespace mssv::ts
#endif
