// Licensed under the Open Software License v. 3.0.
#ifndef MSSV_TS_HANDSHAKE_FIELDS_H
#define MSSV_TS_HANDSHAKE_FIELDS_H
#include "mssv/ts_command_text.h"
#include "mssv/ts_crypto.h"
#include "mssv/ts_identity.h"
#include "mssv/ts_license.h"
#include "mssv/ts_pending_keys.h"
#include "mssv/ts_quicklz.h"
#include <openssl/evp.h>

namespace mssv::ts {
using InitAlpha=std::array<std::uint8_t,10>;
struct LegacyHandshakeFields {
    InitAlpha alpha{},beta{};
    PublicKeyDer omega{};
    std::size_t omega_size=0;
};
struct ModernHandshakeFields {
    std::array<std::uint8_t,54> beta{};
    PublicKeyDer omega{};
    std::array<std::uint8_t,max_license_size> license{};
    std::array<std::uint8_t,72> proof{};
    std::size_t omega_size=0,license_size=0,proof_size=0;
};
namespace handshake_detail {
// Canonical padded standard base64, permitting TeamSpeak's escaped slash.
// No whitespace, URL-safe alphabet, noncanonical pad bits or other escapes.
// Output is private candidate storage owned by the caller of this helper.
inline std::optional<std::size_t> decode(std::string_view value,
    std::span<std::uint8_t> out) noexcept
{
    const auto digit=[](char c)->int{
        if(c>='A'&&c<='Z')return c-'A';
        if(c>='a'&&c<='z')return c-'a'+26;
        if(c>='0'&&c<='9')return c-'0'+52;
        if(c=='+')return 62;
        if(c=='/')return 63;
        return -1;
    };
    if(value.empty()||value.size()>8*((out.size()+2)/3))return std::nullopt;
    std::size_t pos=0,written=0;
    while(pos<value.size()){
        std::array<char,4> chars{};
        for(auto& c:chars){
            if(pos==value.size())return std::nullopt;
            c=value[pos++];
            if(c=='\\'){
                if(pos==value.size()||value[pos++]!='/')return std::nullopt;
                c='/';
            }
        }
        const int a=digit(chars[0]),b=digit(chars[1]);
        const int c=chars[2]=='='?0:digit(chars[2]);
        const int d=chars[3]=='='?0:digit(chars[3]);
        if(a<0||b<0||c<0||d<0)return std::nullopt;
        const bool pad2=chars[2]=='=',pad1=chars[3]=='=';
        if((pad2&&(!pad1||(b&15)))||(!pad2&&pad1&&(c&3))||
            ((pad2||pad1)&&pos!=value.size()))return std::nullopt;
        const std::size_t count=pad2?1:pad1?2:3;
        if(count>out.size()-written)return std::nullopt;
        out[written++]=static_cast<std::uint8_t>((a<<2)|(b>>4));
        if(count>1)out[written++]=static_cast<std::uint8_t>((b<<4)|(c>>2));
        if(count>2)out[written++]=static_cast<std::uint8_t>((c<<6)|d);
    }
    return written;
}
inline bool parse(std::string_view text,std::string_view name,std::size_t count,
    ParsedCommandText& parsed) noexcept
{
    return parse_command_text(text,CommandTextKind::named,parsed)&&
        parsed.name==name&&parsed.row_count==1&&!parsed.option_count&&parsed.field_count==count;
}
inline std::string_view field(const ParsedCommandText& p,std::string_view key) noexcept
{
    for(std::size_t i=0;i<p.field_count;++i)if(p.fields[i].key==key)return p.fields[i].value;
    return {};
}
}
// Construct the managed Init1 step4 command. The owner generates fresh
// unpredictable alpha for this attempt and retains it until key negotiation.
// This is serialization only; never treats the public identity as trust.
[[nodiscard]] inline std::optional<std::size_t> build_clientinitiv_command(
    const Identity& identity,const InitAlpha& alpha,std::span<char> out) noexcept
{
    std::array<unsigned char,17> encoded{};
    if(EVP_EncodeBlock(encoded.data(),alpha.data(),static_cast<int>(alpha.size()))!=16)
        return std::nullopt;
    std::array<char,108> omega{};
    const auto length=identity.public_base64(omega);
    if(!length)return std::nullopt;
    const std::array<CommandField,4> fields{{
        {"alpha",{reinterpret_cast<const char*>(encoded.data()),16}},
        {"omega",{omega.data(),*length}},{"ot","1"},{"ip",""}
    }};
    return build_command_text("clientinitiv",fields,out);
}
// Explicit, strict single-row profiles; no implicit downgrade. These are
// untrusted wire fields, NOT proof or an activated session. Modern extension fields
// are opaque and ignored. On failure clear output.
[[nodiscard]] inline bool parse_legacy_handshake(std::string_view text,
    LegacyHandshakeFields& out) noexcept
{
    out={};LegacyHandshakeFields candidate{};ParsedCommandText p{};
    if(!handshake_detail::parse(text,"initivexpand",3,p))return false;
    const auto a=handshake_detail::decode(handshake_detail::field(p,"alpha"),candidate.alpha);
    const auto b=handshake_detail::decode(handshake_detail::field(p,"beta"),candidate.beta);
    const auto o=handshake_detail::decode(handshake_detail::field(p,"omega"),candidate.omega);
    if(a!=candidate.alpha.size()||b!=candidate.beta.size()||!o||!*o)return false;
    candidate.omega_size=*o;out=candidate;return true;
}
[[nodiscard]] inline bool parse_modern_handshake(std::string_view text,
    ModernHandshakeFields& out) noexcept
{
    out={};ModernHandshakeFields candidate{};
    // Match the successful standalone observer's required-field extraction.
    // Modern negotiation may carry opaque extension parameters, including
    // bare flags. They are never used as trust or cryptographic input.
    // Keep a separate bounded grammar rather than weakening application
    // command parsing: one exact name, no rows/control bytes, no duplicate
    // keys (including the license alias), and canonical required base64.
    constexpr std::string_view prefix="initivexpand2 ";
    if(text.size()>12288||!text.starts_with(prefix)||!valid_command_utf8(text)||
        text.find('|')!=std::string_view::npos||
        !std::all_of(text.begin(),text.end(),command_detail::raw_byte_allowed))return false;
    text.remove_prefix(prefix.size());
    std::array<std::string_view,32> seen{};
    std::size_t count=0;
    std::string_view beta,omega,license,proof;
    bool has_license=false;
    const auto key_char=[](char c){return (c>='a'&&c<='z')||
        (c>='A'&&c<='Z')||(c>='0'&&c<='9')||c=='_';};
    while(!text.empty()){
        command_detail::skip_spaces(text);
        if(text.empty())break;
        const auto next=text.find(' ');
        const auto token=text.substr(0,next);
        text=next==std::string_view::npos?std::string_view{}:text.substr(next+1);
        const auto eq=token.find('=');
        const auto key=token.substr(0,eq);
        if(key.empty()||key.size()>64||count==seen.size()||
            !std::all_of(key.begin(),key.end(),key_char))return false;
        for(std::size_t i=0;i<count;++i)if(seen[i]==key)return false;
        seen[count++]=key;
        const auto value=eq==std::string_view::npos?std::string_view{}:token.substr(eq+1);
        if(key=="beta")beta=value;
        else if(key=="omega")omega=value;
        else if(key=="proof")proof=value;
        else if(key=="l"||key=="license"){
            if(has_license)return false;
            has_license=true;license=value;
        }
        // Unrecognized fields are bounded, opaque and ignored; required
        // fields must decode below. An extension cannot replace one.
    }
    const auto b=handshake_detail::decode(beta,candidate.beta);
    const auto o=handshake_detail::decode(omega,candidate.omega);
    const auto l=handshake_detail::decode(license,candidate.license);
    const auto s=handshake_detail::decode(proof,candidate.proof);
    if(b!=candidate.beta.size()||!o||!*o||!l||!*l||!s||!*s)return false;
    candidate.omega_size=*o;candidate.license_size=*l;candidate.proof_size=*s;
    out=candidate;return true;
}
// Narrow initial single-datagram negotiation profile. The dummy EAX
// key is public: a decoded command is only an untrusted candidate.
// Fragmented negotiation requires separate integration. A single
// compressed datagram is decoded with a strict handshake text bound.
// This provisional profile uses the normal 500-byte wire bound.
// Never use as a session fallback.
namespace handshake_detail {
[[nodiscard]] inline std::optional<std::string_view> open_initial_command(
    std::span<const std::uint8_t> raw,std::span<std::uint8_t> scratch) noexcept
{
    if(raw.size()>normal_outgoing_limit)return std::nullopt;
    const auto packet=parse_datagram(Direction::server_to_client,raw);
    if(!packet||packet->header.type!=Type::command||packet->header.packet_id!=0||
        (packet->header.flags&~(static_cast<unsigned>(Flag::new_protocol)|
            static_cast<unsigned>(Flag::compressed)))!=0||
        packet->payload.empty())return std::nullopt;
    const auto decoded=open_bootstrap_packet(Direction::server_to_client,raw,scratch);
    if(!decoded)return std::nullopt;
    return std::string_view(reinterpret_cast<const char*>(scratch.data()),decoded->size);
}
// Worst case escaped base64 is twice the padded encoded size. Allow
// enough room for the capped license, public DER, beta, proof and names;
// never allocate based on the untrusted QuickLZ length declaration.
inline constexpr std::size_t initial_text_limit=12288;
template<class Fields,class Parse>
[[nodiscard]] inline bool parse_initial_fields(std::span<const std::uint8_t> raw,
    std::span<std::uint8_t> scratch,Fields& fields,Parse parse) noexcept
{
    fields={};
    const auto text=open_initial_command(raw,scratch);
    if(!text)return false;
    const auto flags=raw[mac_size+header_size(Direction::server_to_client)-1];
    if((flags&static_cast<std::uint8_t>(Flag::compressed))==0)return parse(*text,fields);
    std::array<std::uint8_t,initial_text_limit> expanded{};
    const auto decoded=QuickLzDecoder::decode(
        std::span<const std::uint8_t>(scratch).first(text->size()),expanded);
    if(decoded.status!=QuickLzDecoder::Status::ok||!decoded.size)return false;
    return parse(std::string_view(reinterpret_cast<const char*>(expanded.data()),decoded.size),fields);
}
}
[[nodiscard]] inline bool decode_initial_negotiation(std::span<const std::uint8_t> raw,
    std::span<std::uint8_t> scratch,LegacyHandshakeFields& fields) noexcept
{
    return handshake_detail::parse_initial_fields(raw,scratch,fields,parse_legacy_handshake);
}
[[nodiscard]] inline bool decode_initial_negotiation(std::span<const std::uint8_t> raw,
    std::span<std::uint8_t> scratch,ModernHandshakeFields& fields) noexcept
{
    return handshake_detail::parse_initial_fields(raw,scratch,fields,parse_modern_handshake);
}
// Bind legacy ECDH to this attempt's alpha and independently provisioned
// server P-256 point. Caller owns/wipes the secret and must still prove
// possession by authenticated session confirmation on the same endpoint.
[[nodiscard]] inline bool prepare_pinned_legacy_secret(const Identity& identity,
    const InitAlpha& expected_alpha,const PublicPoint& pinned,
    const LegacyHandshakeFields& fields,SharedSecret& out) noexcept
{
    out.fill(0);
    if(fields.alpha!=expected_alpha||fields.omega_size==0||
        fields.omega_size>fields.omega.size())return false;
    PublicPoint presented{};
    if(!Identity::parse_public_der(std::span{fields.omega}.first(fields.omega_size),presented)||
        presented!=pinned)return false;
    return identity.legacy_shared_secret(presented,out);
}
[[nodiscard]] inline bool prepare_pinned_legacy_session(const Identity& identity,
    const InitAlpha& expected_alpha,const PublicPoint& pinned,
    const LegacyHandshakeFields& fields,PendingSessionKeys& pending) noexcept
{
    if(pending.ready())return false;
    SharedSecret shared{};
    const bool ok=prepare_pinned_legacy_secret(identity,expected_alpha,pinned,fields,shared)&&
        pending.initialize(expected_alpha,fields.beta,shared);
    OPENSSL_cleanse(shared.data(),shared.size());return ok;
}
} // namespace mssv::ts
#endif
