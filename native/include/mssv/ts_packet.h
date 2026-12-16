// Licensed under the Open Software License v. 3.0.
// Wire layout ported from TSLib/Full/Packet.cs, PacketType.cs and PacketHandler.cs.
#ifndef MSSV_TS_PACKET_H
#define MSSV_TS_PACKET_H
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <functional>
#include <span>

namespace mssv::ts {
enum class Direction { server_to_client, client_to_server };
enum class Type : std::uint8_t {
    voice = 0, voice_whisper = 1, command = 2, command_low = 3,
    ping = 4, pong = 5, ack = 6, ack_low = 7, init1 = 8
};
enum class Flag : std::uint8_t {
    fragmented = 0x10, new_protocol = 0x20, compressed = 0x40, unencrypted = 0x80
};

inline constexpr std::size_t mac_size = 8;
inline constexpr std::size_t type_count = 9;
inline constexpr std::size_t normal_outgoing_limit = 500;
inline constexpr std::size_t receive_buffer_limit = 4096;

[[nodiscard]] constexpr bool valid(Type type) noexcept
{
    return static_cast<unsigned>(type) < type_count;
}
[[nodiscard]] constexpr bool valid(Direction direction) noexcept
{
    return direction == Direction::server_to_client || direction == Direction::client_to_server;
}
[[nodiscard]] constexpr std::size_t header_size(Direction direction) noexcept
{
    return direction == Direction::server_to_client ? 3 : 5;
}
[[nodiscard]] constexpr std::uint16_t read_be16(const std::uint8_t* p) noexcept
{
    return static_cast<std::uint16_t>((static_cast<unsigned>(p[0]) << 8) | p[1]);
}
constexpr void write_be16(std::uint8_t* p, std::uint16_t n) noexcept
{
    p[0] = static_cast<std::uint8_t>(n >> 8);
    p[1] = static_cast<std::uint8_t>(n);
}

// Compare byte ranges using the standard total pointer order, including
// separately allocated buffers. Empty ranges cannot overlap.
[[nodiscard]] inline bool byte_spans_overlap(std::span<const std::uint8_t> a,
    std::span<const std::uint8_t> b) noexcept
{
    if(a.empty()||b.empty())return false;
    const std::less<const std::uint8_t*> less{};
    return less(a.data(),b.data()+b.size())&&less(b.data(),a.data()+a.size());
}

struct Header {
    std::uint16_t packet_id = 0;
    std::uint16_t client_id = 0; // client-to-server only
    Type type = Type::voice;
    std::uint8_t flags = 0;      // high nibble only
    [[nodiscard]] constexpr bool has(Flag flag) const noexcept
    {
        return (flags & static_cast<std::uint8_t>(flag)) != 0;
    }
};

// Build only the associated header, not a MAC or authenticated packet.
// On rejection, output is untouched. No allocation or unaligned casts.
[[nodiscard]] inline bool encode_header(Direction direction, const Header& h,
                                        std::span<std::uint8_t> output) noexcept
{
    if (!valid(direction) || !valid(h.type) || (h.flags & 0x0f) != 0 || output.size() < header_size(direction) ||
        (direction == Direction::server_to_client && h.client_id != 0))
        return false;
    write_be16(output.data(), h.packet_id);
    if (direction == Direction::client_to_server)
        write_be16(output.data() + 2, h.client_id);
    output[header_size(direction) - 1] = static_cast<std::uint8_t>(h.type) | h.flags;
    return true;
}

struct DatagramView {
    Header header;
    std::span<const std::uint8_t> mac;
    std::span<const std::uint8_t> associated_header;
    std::span<const std::uint8_t> payload;
};

// Borrowed, UNAUTHENTICATED view. Caller retains input lifetime and must
// authenticate/decrypt before acting on fields or updating counters.
// Reject unknown type nibble early; allow whisper's larger packet and
// existing receive-buffer bound rather than imposing normal send size.
[[nodiscard]] inline std::optional<DatagramView> parse_datagram(
    Direction direction, std::span<const std::uint8_t> raw) noexcept
{
    if (!valid(direction)) return std::nullopt;
    const auto size = header_size(direction);
    if (raw.size() < mac_size + size || raw.size() > receive_buffer_limit)
        return std::nullopt;
    const auto h = raw.subspan(mac_size, size);
    const auto type = static_cast<Type>(h.back() & 0x0f);
    if (!valid(type)) return std::nullopt;
    Header decoded{read_be16(h.data()), 0, type, static_cast<std::uint8_t>(h.back() & 0xf0)};
    if (direction == Direction::client_to_server)
        decoded.client_id = read_be16(h.data() + 2);
    return DatagramView{decoded, raw.first(mac_size), h, raw.subspan(mac_size + size)};
}

[[nodiscard]] constexpr std::array<std::uint8_t, 2> encode_ack(std::uint16_t id) noexcept
{
    std::array<std::uint8_t, 2> result{};
    write_be16(result.data(), id);
    return result;
}
[[nodiscard]] inline std::optional<std::uint16_t> decode_ack(
    std::span<const std::uint8_t> authenticated_payload) noexcept
{
    if (authenticated_payload.size() < 2) return std::nullopt;
    return read_be16(authenticated_payload.data()); // legacy accepts trailing bytes
}

struct Sequence { std::uint16_t id = 0; std::uint32_t generation = 0; };

// One outgoing counter per type, exactly matching the managed initial
// client command skip and fixed Init1 ID. No generation reuse: refuse
// exhaustion rather than wrapping the generation of an encrypted packet.
// Caller must serialize and never retry with a freshly allocated ID.
class OutgoingSequences final {
public:
    void reset() noexcept { sequences_ = {}; exhausted_ = {}; }
    [[nodiscard]] bool skip_legacy_client_init() noexcept
    {
        const auto i = static_cast<std::size_t>(Type::command);
        if (exhausted_[i] || sequences_[i].id != 0 || sequences_[i].generation != 0)
            return false;
        sequences_[i].id = 1;
        return true;
    }
    [[nodiscard]] std::optional<Sequence> take(Type type) noexcept
    {
        if (!valid(type)) return std::nullopt;
        if (type == Type::init1) return Sequence{101, 0};
        const auto i = static_cast<std::size_t>(type);
        if (exhausted_[i]) return std::nullopt;
        const auto result = sequences_[i];
        auto& next = sequences_[i];
        if (next.id == 0xffffu) {
            if (next.generation == 0xffffffffu) exhausted_[i] = true;
            else { next.id = 0; ++next.generation; }
        } else ++next.id;
        return result;
    }
private:
    std::array<Sequence, type_count> sequences_{};
    std::array<bool, type_count> exhausted_{};
};
} // namespace mssv::ts
#endif
