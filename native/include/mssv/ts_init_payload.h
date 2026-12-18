// Licensed under the Open Software License v. 3.0.
#ifndef MSSV_TS_INIT_PAYLOAD_H
#define MSSV_TS_INIT_PAYLOAD_H
#include "mssv/ts_init_challenge.h"
#include "mssv/ts_packet.h"
#include <algorithm>
#include <optional>

namespace mssv::ts {
inline constexpr std::uint32_t init_version=1566914096u;
inline constexpr std::size_t init_challenge_size=233;
inline constexpr std::size_t init_reply_prefix_size=301;
inline constexpr std::size_t init_client_payload_limit=
    normal_outgoing_limit-mac_size-header_size(Direction::client_to_server);
namespace init_detail {
constexpr void put32(std::uint8_t* p,std::uint32_t v) noexcept
{
    for(unsigned i=0;i<4;++i)p[i]=static_cast<std::uint8_t>(v>>(24-8*i));
}
constexpr std::uint32_t get32(const std::uint8_t* p) noexcept
{
    std::uint32_t v=0;
    for(unsigned i=0;i<4;++i)v=(v<<8)|p[i];
    return v;
}
}
enum class InitServerKind { echo, error, challenge, restart };
struct InitServerPayload {
    InitServerKind kind;
    std::span<const std::uint8_t> bytes;
};
// Borrowed, unauthenticated syntax only. Owner enforces expected phase,
// endpoint, retry/deadline limits and fresh challenge association.
[[nodiscard]] inline std::optional<InitServerPayload> parse_init_server_payload(
    std::span<const std::uint8_t> data) noexcept
{
    if(data.empty())return std::nullopt;
    switch(data[0]){
    case 1:
        if(data.size()==21)return InitServerPayload{InitServerKind::echo,data};
        if(data.size()==5)return InitServerPayload{InitServerKind::error,data};
        return std::nullopt;
    case 3:
        if(data.size()==init_challenge_size)return InitServerPayload{InitServerKind::challenge,data};
        return std::nullopt;
    case 0x7f:
        // Deliberately narrow managed restart handling to a single byte.
        if(data.size()==1)return InitServerPayload{InitServerKind::restart,data};
        return std::nullopt;
    default:return std::nullopt;
    }
}
[[nodiscard]] inline std::optional<std::uint32_t> init_error_code(
    std::span<const std::uint8_t> data) noexcept
{
    if(data.size()!=5||data[0]!=1)return std::nullopt;
    return init_detail::get32(data.data()+1);
}
// Caller supplies timestamp and fresh random word. No clock/RNG or
// network dependency; caller must use an appropriate randomness source.
[[nodiscard]] inline std::array<std::uint8_t,21> build_init_step0(
    std::uint32_t timestamp,std::uint32_t random_word) noexcept
{
    std::array<std::uint8_t,21> out{};
    init_detail::put32(out.data(),init_version);
    init_detail::put32(out.data()+5,timestamp);
    init_detail::put32(out.data()+9,random_word);
    return out;
}
[[nodiscard]] inline std::optional<std::array<std::uint8_t,25>> build_init_step2(
    std::span<const std::uint8_t> server_echo) noexcept
{
    if(server_echo.size()!=21||server_echo[0]!=1)return std::nullopt;
    std::array<std::uint8_t,25> out{};
    init_detail::put32(out.data(),init_version);out[4]=2;
    std::copy(server_echo.begin()+1,server_echo.end(),out.begin()+5);
    return out;
}
struct InitChallengePayload {
    ChallengeInteger x{},modulus{};
    std::int32_t level=0;
};
[[nodiscard]] inline std::optional<InitChallengePayload> parse_init_challenge(
    std::span<const std::uint8_t> data) noexcept
{
    if(data.size()!=init_challenge_size||data[0]!=3)return std::nullopt;
    const auto level=init_detail::get32(data.data()+129);
    if(level>InitChallenge::max_level)return std::nullopt; // also rejects negative signed values
    InitChallengePayload parsed{};
    std::copy_n(data.begin()+1,64,parsed.x.begin());
    std::copy_n(data.begin()+65,64,parsed.modulus.begin());
    if(std::all_of(parsed.modulus.begin(),parsed.modulus.end(),[](auto b){return b==0;}))
        return std::nullopt;
    parsed.level=static_cast<std::int32_t>(level);
    return parsed;
}
// The caller must pass the solution computed for these exact challenge
// bytes and the already escaped clientinitiv command. No secret generation
// or phase transition here. Buffers must be disjoint; no writes on rejection.
[[nodiscard]] inline std::optional<std::size_t> build_init_step4(
    std::span<const std::uint8_t> challenge,const ChallengeInteger& solution,
    std::span<const std::uint8_t> command,std::span<std::uint8_t> out) noexcept
{
    const auto parsed=parse_init_challenge(challenge);
    if(!parsed||!std::lexicographical_compare(solution.begin(),solution.end(),
        parsed->modulus.begin(),parsed->modulus.end())||
        command.empty()||command.size()>init_client_payload_limit-init_reply_prefix_size||
        out.size()<init_reply_prefix_size+command.size()||
        std::find(command.begin(),command.end(),0)!=command.end())return std::nullopt;
    const auto written=out.first(init_reply_prefix_size+command.size());
    if(byte_spans_overlap(written,challenge)||byte_spans_overlap(written,solution)||
        byte_spans_overlap(written,command))return std::nullopt;
    init_detail::put32(out.data(),init_version);out[4]=4;
    std::copy(challenge.begin()+1,challenge.end(),out.begin()+5);
    std::copy(solution.begin(),solution.end(),out.begin()+237);
    std::copy(command.begin(),command.end(),out.begin()+init_reply_prefix_size);
    return init_reply_prefix_size+command.size();
}
} // namespace mssv::ts
#endif
