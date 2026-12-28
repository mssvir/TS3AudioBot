// Licensed under the Open Software License v. 3.0.
#ifndef MSSV_TS_CLIENT_COMMANDS_H
#define MSSV_TS_CLIENT_COMMANDS_H
#include "mssv/ts_command_text.h"
#include <charconv>
#include <cstdint>

namespace mssv::ts {
// The owner supplies a coherent signed version tuple, identity UID and
// valid key offset for the same identity. Password fields are already
// hashed protocol strings (or empty), never plaintext password input.
// All strings are unescaped; output is sensitive and caller-owned.
// Serialization only: no signature/hash validation, send or state change.
struct ClientInitFields {
    std::string_view nickname,version,platform;
    bool input_hardware=true,output_hardware=true;
    std::string_view default_channel,default_channel_password_hash,server_password_hash;
    std::string_view meta_data,version_sign;
    std::uint64_t key_offset=0;
    std::string_view nickname_phonetic,default_token,hwid;
};
[[nodiscard]] inline std::optional<std::size_t> build_clientinit_command(
    const ClientInitFields& init,std::span<char> out) noexcept
{
    std::array<char,20> offset{};
    const auto converted=std::to_chars(offset.data(),offset.data()+offset.size(),init.key_offset);
    if(converted.ec!=std::errc{})return std::nullopt;
    const std::string_view decimal(offset.data(),static_cast<std::size_t>(converted.ptr-offset.data()));
    const std::array<CommandField,14> fields{{
        {"client_nickname",init.nickname},
        {"client_version",init.version},
        {"client_platform",init.platform},
        {"client_input_hardware",init.input_hardware?"1":"0"},
        {"client_output_hardware",init.output_hardware?"1":"0"},
        {"client_default_channel",init.default_channel},
        {"client_default_channel_password",init.default_channel_password_hash},
        {"client_server_password",init.server_password_hash},
        {"client_meta_data",init.meta_data},
        {"client_version_sign",init.version_sign},
        {"client_key_offset",decimal},
        {"client_nickname_phonetic",init.nickname_phonetic},
        {"client_default_token",init.default_token},
        {"hwid",init.hwid}
    }};
    return build_command_text("clientinit",fields,out);
}
enum class DisconnectReason : std::uint16_t {
    user_action=0,user_or_channel_moved=1,subscription_changed=2,timeout=3,
    kicked_from_channel=4,kicked_from_server=5,banned=6,server_stopped=7,
    left_server=8,channel_updated=9,server_or_channel_edited=10,
    server_shutdown=11,socket_error=1000
};
// Mirrors the managed reason enum. The normal voluntary disconnect uses
// left_server. The owner chooses legal outgoing reasons and session phase.
[[nodiscard]] inline std::optional<std::size_t> build_clientdisconnect_command(
    DisconnectReason reason,std::string_view message,std::span<char> out) noexcept
{
    const auto value=static_cast<std::uint16_t>(reason);
    if(value>11&&value!=1000)return std::nullopt;
    std::array<char,5> reason_text{};
    const auto converted=std::to_chars(reason_text.data(),reason_text.data()+reason_text.size(),value);
    if(converted.ec!=std::errc{})return std::nullopt;
    const std::array<CommandField,2> fields{{
        {"reasonid",std::string_view(reason_text.data(),static_cast<std::size_t>(converted.ptr-reason_text.data()))},
        {"reasonmsg",message}
    }};
    return build_command_text("clientdisconnect",fields,out);
}
} // namespace mssv::ts
#endif
