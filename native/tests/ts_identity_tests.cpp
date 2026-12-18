#include "mssv/ts_handshake_fields.h"
#include <string>
#include <algorithm>
#include <array>
#include <iostream>
#include <stdexcept>
#include <string_view>
#ifdef __linux__
#include "../src/test_identity_store.h"
#include <cstdlib>
#include <filesystem>
#endif
namespace {
using namespace mssv::ts;
void expect(bool v,const char* m){if(!v)throw std::runtime_error(m);}
void handshake_fields()
{
    Identity client,server;
    std::array<std::uint8_t,32> scalar{};scalar.back()=1;
    expect(client.import_scalar(scalar),"client fixture");
    scalar.back()=2;expect(server.import_scalar(scalar),"server fixture");
    InitAlpha alpha{};PublicPoint pin{},wrong{};
    expect(server.public_point(pin)&&client.public_point(wrong),"independent synthetic pins");
    std::array<char,512> command{};
    const auto length=build_clientinitiv_command(client,alpha,command);
    expect(length.has_value(),"clientinitiv serialization");
    ParsedCommandText parsed{};
    expect(parse_command_text({command.data(),*length},CommandTextKind::named,parsed)&&
        parsed.name=="clientinitiv"&&parsed.field_count==4&&
        parsed.fields[0].value=="AAAAAAAAAAAAAA=="&&parsed.fields[2].value=="1"&&
        parsed.fields[3].value.empty(),"managed clientinitiv fields");
    std::array<char,108> public_text{};
    const auto n=server.public_base64(public_text);expect(n.has_value(),"server DER text");
    const std::string omega(public_text.data(),*n);
    const std::string legacy="initivexpand alpha=AAAAAAAAAAAAAA== beta=AAAAAAAAAAAAAA== omega="+omega;
    LegacyHandshakeFields fields{};
    expect(parse_legacy_handshake(legacy,fields),"legacy decode");
    SharedSecret shared{},reference{};
    expect(prepare_pinned_legacy_secret(client,alpha,pin,fields,shared)&&
        server.legacy_shared_secret(wrong,reference)&&shared==reference,"pinned legacy ECDH");
    expect(!prepare_pinned_legacy_secret(client,alpha,wrong,fields,shared)&&
        shared==SharedSecret{},"wrong pin");
    auto other_alpha=alpha;other_alpha[0]=1;
    expect(!prepare_pinned_legacy_secret(client,other_alpha,pin,fields,shared)&&
        shared==SharedSecret{},"wrong attempt alpha");
    const std::string noncanonical="initivexpand alpha=AAAAAAAAAAAAAB== beta=AAAAAAAAAAAAAA== omega="+omega;
    expect(!parse_legacy_handshake(noncanonical,fields)&&fields.omega_size==0,"reject noncanonical pad bits");
    expect(!parse_legacy_handshake(legacy+" alpha=AAAA",fields)&&
        !parse_legacy_handshake(legacy+" -x",fields)&&!parse_legacy_handshake(legacy+"| a=b",fields),
        "reject duplicate, options and multi-row input");
    const std::string modern="initivexpand2 beta="+std::string(72,'A')+
        " omega="+omega+" license=\\/w== proof=AQ==";
    ModernHandshakeFields m{};
    expect(parse_modern_handshake(modern,m)&&m.beta.size()==54&&m.license_size==1&&
        m.license[0]==255&&m.proof_size==1&&m.proof[0]==1,"modern escaped base64 fields");
    const std::string modern_wire="initivexpand2 beta="+std::string(72,'A')+
        " omega="+omega+" l=\\/w== proof=AQ== ot=1 tvd=";
    expect(parse_modern_handshake(modern_wire,m)&&m.license_size==1&&m.license[0]==255&&
        m.proof_size==1&&m.proof[0]==1,"managed wire names and optional fields");
    expect(parse_modern_handshake(modern_wire+" time=123 root=AAAA",m)&&
        m.license_size==1&&m.license[0]==255&&m.proof_size==1&&m.proof[0]==1,
        "documented optional fields cannot replace cryptographic fields");
    expect(!parse_modern_handshake(modern_wire+" time=123 time=456",m)&&m.license_size==0,
        "reject duplicate informational field");
    expect(!parse_modern_handshake(modern+" l=AA==",m)&&m.license_size==0,
        "reject conflicting license aliases");
    expect(!parse_legacy_handshake(modern,fields)&&!parse_modern_handshake(legacy,m)&&
        m.license_size==0,"no implicit mode fallback");
    expect(parse_modern_handshake(modern+" unknown=1 tvd",m)&&m.license_size==1&&
        m.proof_size==1,"observer-compatible opaque extension and bare flag");
    expect(parse_modern_handshake(modern+" FutureField=opaque",m)&&m.beta.size()==54,
        "extension key is not a cryptographic field");
    expect(!parse_modern_handshake(modern+" unknown=1 unknown=2",m)&&m.license_size==0,
        "duplicate extension rejected");
    expect(!parse_modern_handshake(modern+" -x",m)&&
        !parse_modern_handshake(modern+"| x=y",m)&&
        !parse_modern_handshake(modern+"\nunknown=1",m),"reject options rows controls");
    expect(!parse_modern_handshake(modern+" beta",m)&&
        !parse_modern_handshake("initivexpand2 beta omega=AAAA l=AQ== proof=AQ==",m),
        "required field still requires canonical base64");
    std::string excess=modern;
    for(unsigned i=0;i<32;++i)excess+=" x"+std::to_string(i)+"=1";
    expect(!parse_modern_handshake(excess,m)&&m.license_size==0,"extension count bounded");
    std::array<std::uint8_t,receive_buffer_limit> raw{},scratch{};
    const auto seal=[&](Header header,std::string_view command){
        return seal_bootstrap_packet(Direction::server_to_client,header,
            {reinterpret_cast<const std::uint8_t*>(command.data()),command.size()},raw);
    };
    const auto legacy_size=seal(Header{0,0,Type::command,0},legacy);
    expect(legacy_size&&decode_initial_negotiation(std::span{raw}.first(*legacy_size),scratch,fields)&&
        fields.omega_size!=0&&!decode_initial_negotiation(std::span{raw}.first(*legacy_size),scratch,m)&&
        m.omega_size==0,"legacy wire is only a typed untrusted candidate");
    expect(!decode_initial_negotiation(std::span{raw}.first(*legacy_size),raw,fields)&&
        fields.omega_size==0,"overlap rejected");
    raw[0]^=1;
    expect(!decode_initial_negotiation(std::span{raw}.first(*legacy_size),scratch,fields)&&
        fields.omega_size==0,"wrong bootstrap tag");
    for(const Header rejected:{Header{1,0,Type::command,0},Header{0,0,Type::command_low,0},
        Header{0,0,Type::command,static_cast<std::uint8_t>(Flag::fragmented)},
        Header{0,0,Type::command,static_cast<std::uint8_t>(Flag::compressed)},
        Header{0,0,Type::ack,0}}){
        const auto size=seal(rejected,legacy);
        expect(size&&!decode_initial_negotiation(std::span{raw}.first(*size),scratch,fields)&&
            fields.omega_size==0,"reject wrong initial header");
    }
    std::array<std::uint8_t,normal_outgoing_limit+1> oversized_wire{};
    expect(!decode_initial_negotiation(oversized_wire,scratch,fields)&&fields.omega_size==0,
        "oversized initial datagram rejected");
    const auto modern_size=seal(Header{0,0,Type::command,static_cast<std::uint8_t>(Flag::new_protocol)},modern);
    expect(modern_size&&decode_initial_negotiation(std::span{raw}.first(*modern_size),scratch,m)&&
        m.license_size==1&&!decode_initial_negotiation(std::span{raw}.first(*modern_size),scratch,fields),
        "modern wire candidate with no legacy fallback");
    std::array<std::uint8_t,1024> compressed{};
    const auto seal_compressed=[&](std::string_view command){
        const auto packed=QuickLzEncoder::encode(
            {reinterpret_cast<const std::uint8_t*>(command.data()),command.size()},compressed);
        expect(packed.status==QuickLzEncoder::Status::ok,"QuickLZ fixture");
        return seal_bootstrap_packet(Direction::server_to_client,
            Header{0,0,Type::command,static_cast<std::uint8_t>(
                static_cast<unsigned>(Flag::compressed)|static_cast<unsigned>(Flag::new_protocol))},
            std::span{compressed}.first(packed.size),raw);
    };
    const auto compressed_legacy=seal_compressed(legacy);
    expect(compressed_legacy&&decode_initial_negotiation(std::span{raw}.first(*compressed_legacy),
        scratch,fields)&&fields.alpha==alpha&&fields.omega_size!=0,
        "compressed legacy candidate");
    const auto compressed_modern=seal_compressed(modern);
    expect(compressed_modern&&decode_initial_negotiation(std::span{raw}.first(*compressed_modern),
        scratch,m)&&m.license_size==1&&m.license[0]==255&&
        !decode_initial_negotiation(std::span{raw}.first(*compressed_modern),scratch,fields),
        "compressed modern candidate preserves selected mode");
    const std::array<std::uint8_t,9> excessive{0x46,9,0,0,0,1,0x30,0,0};
    const auto excessive_size=seal_bootstrap_packet(Direction::server_to_client,
        Header{0,0,Type::command,static_cast<std::uint8_t>(Flag::compressed)},excessive,raw);
    expect(excessive_size&&!decode_initial_negotiation(std::span{raw}.first(*excessive_size),
        scratch,m)&&m.omega_size==0,"reject expanded length beyond fixed bound");
}
void exercise()
{
    Identity a,b;
    std::array<std::uint8_t,32> scalar{};
    expect(!a.import_scalar(scalar),"zero rejected");
    scalar.fill(0xff);expect(!a.import_scalar(scalar),"out of range rejected");
    scalar.fill(0);scalar.back()=1;
    expect(a.import_scalar(scalar),"fixture scalar one");
    const PublicPoint generator{4,
        0x6b,0x17,0xd1,0xf2,0xe1,0x2c,0x42,0x47,0xf8,0xbc,0xe6,0xe5,0x63,0xa4,0x40,0xf2,
        0x77,0x03,0x7d,0x81,0x2d,0xeb,0x33,0xa0,0xf4,0xa1,0x39,0x45,0xd8,0x98,0xc2,0x96,
        0x4f,0xe3,0x42,0xe2,0xfe,0x1a,0x7f,0x9b,0x8e,0xe7,0xeb,0x4a,0x7c,0x0f,0x9e,0x16,
        0x2b,0xce,0x33,0x57,0x6b,0x31,0x5e,0xce,0xcb,0xb6,0x40,0x68,0x37,0xbf,0x51,0xf5};
    PublicPoint pa{},pb{};
    expect(a.public_point(pa)&&pa==generator,"P256 generator");
    PublicKeyDer der{};
    const auto n=a.public_der(der);
    expect(n&&*n==77&&der[0]==0x30&&der[1]==75&&der[2]==3&&der[4]==7&&der[8]==32&&
        der[9]==2&&der[10]==32&&std::equal(pa.begin()+1,pa.begin()+33,der.begin()+11),"DER fixture");
    PublicPoint parsed{};
    expect(Identity::parse_public_der(std::span{der}.first(*n),parsed)&&parsed==pa,"public import");
    std::array<std::uint8_t,44> priv{};
    const auto pn=a.private_der(priv);
    const std::array<std::uint8_t,12> expected_private{0x30,10,3,2,6,0xc0,2,1,32,2,1,1};
    expect(pn&&*pn==expected_private.size()&&std::equal(expected_private.begin(),expected_private.end(),priv.begin()),
        "exact private DER");
    Identity imported;
    expect(imported.import_private_der(std::span{priv}.first(*pn))&&imported.public_point(parsed)&&parsed==pa,
        "private import");
    std::array<std::uint8_t,80> combined=der;
    combined[1]=78;combined[5]=0x80;combined[77]=2;combined[78]=1;combined[79]=1;
    expect(imported.import_private_der(combined)&&imported.public_point(parsed)&&parsed==pa,"combined import");
    combined[79]=2;
    expect(!imported.import_private_der(combined)&&!imported.ready(),"mismatched combined key");
    auto malformed=priv;malformed[1]=11;
    expect(!imported.import_private_der(std::span{malformed}.first(*pn)),"wrong length");
    expect(!imported.import_private_der(std::span{der}.first(*n)),"public not private");
    expect(!Identity::parse_public_der(std::span{priv}.first(*pn),parsed),"private not public");
    // All strict prefixes and trailing data must be rejected, with no usable key.
    for(std::size_t i=0;i<*pn;++i){
        expect(imported.import_scalar(scalar),"restore fixture before invalid import");
        expect(!imported.import_private_der(std::span{priv}.first(i))&&!imported.ready(),
            "truncated private DER resets identity");
    }
    expect(!imported.import_private_der(std::span{priv}.first(*pn+1)),"trailing private DER");
    for(std::size_t i=0;i<*n;++i)
        expect(!Identity::parse_public_der(std::span{der}.first(i),parsed)&&parsed==PublicPoint{},
            "truncated public DER clears output");
    const std::array<std::uint8_t,13> nonminimal{0x30,11,3,2,6,0xc0,2,1,32,2,2,0,1};
    const std::array<std::uint8_t,12> negative{0x30,10,3,2,6,0xc0,2,1,32,2,1,0x80};
    const std::array<std::uint8_t,13> long_form{0x30,0x81,10,3,2,6,0xc0,2,1,32,2,1,1};
    expect(!imported.import_private_der(nonminimal),"nonminimal integer rejected");
    expect(!imported.import_private_der(negative),"negative integer rejected");
    expect(!imported.import_private_der(long_form),"noncanonical long-form length rejected");
    auto wrong_bits=priv;wrong_bits[4]=7;
    expect(!imported.import_private_der(std::span{wrong_bits}.first(*pn)),"wrong private bit count");
    // High-bit scalar requires the maximum 44-byte private DER and a positive sign pad.
    auto high=scalar;high.fill(0);high[0]=0x80;
    expect(imported.import_scalar(high),"valid high-bit scalar");
    std::array<std::uint8_t,44> high_der{};
    const auto hn=imported.private_der(high_der);
    expect(hn&&*hn==high_der.size()&&high_der[1]==42&&high_der[10]==33&&
        high_der[11]==0&&high_der[12]==0x80,"positive DER sign pad and maximum size");
    PublicPoint high_point{};
    expect(imported.public_point(high_point),"high scalar public point");
    std::array<std::uint8_t,43> short_out{};short_out.fill(0x5a);
    const auto canary=short_out;
    expect(!imported.private_der(short_out)&&short_out==canary,"private DER short output is unchanged");
    expect(imported.import_private_der(high_der)&&imported.public_point(parsed)&&parsed==high_point,
        "high scalar private DER roundtrip");
    const std::array<std::uint8_t,32> order{
        0xff,0xff,0xff,0xff,0x00,0x00,0x00,0x00,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,
        0xbc,0xe6,0xfa,0xad,0xa7,0x17,0x9e,0x84,0xf3,0xb9,0xca,0xc2,0xfc,0x63,0x25,0x51};
    auto last=order;--last.back();
    expect(imported.import_scalar(last),"curve order minus one accepted");
    expect(!imported.import_scalar(order)&&!imported.ready(),"curve order rejected");
    // Independent SHA1/base64 fixture over the exact legacy public DER.
    ClientUid uid1{},uid2{};
    expect(a.uid(uid1)&&a.uid(uid2)&&uid1==uid2&&
        std::string_view(uid1.data(),uid1.size())=="6Gj4WmRDl6pf8IWg27Gh0E2Wq2Q=","exact legacy UID");
    const SharedSecret expected_secret{0xc7,0xf2,0x29,0x7b,0x1d,0x00,0x5a,0x8f,0x5c,0x99,
        0x5f,0xd1,0xd4,0xc8,0x62,0xcc,0x31,0x75,0x37,0x93};
    SharedSecret known_secret{};
    expect(a.legacy_shared_secret(generator,known_secret)&&known_secret==expected_secret,
        "scalar-one ECDH known SHA1 of generator X");
    // Independently generated scalar-one fixtures, never customer keys.
    constexpr std::string_view private_text="MAoDAgbAAgEgAgEB";
    constexpr std::string_view public_text=
        "MEsDAgcAAgEgAiBrF9Hy4SxCR/i85uVjpEDydwN9gS3rM6D0oTlF2JjClgIgT+NC4v4af5uO5+tKfA+eFivOM1drMV7Oy7ZAaDe/UfU=";
    constexpr std::string_view combined_text=
        "ME4DAgeAAgEgAiBrF9Hy4SxCR/i85uVjpEDydwN9gS3rM6D0oTlF2JjClgIgT+NC4v4af5uO5+tKfA+eFivOM1drMV7Oy7ZAaDe/UfUCAQE=";
    constexpr std::string_view official_text=
        "18446744073709551615V128v149gXB2FNGRXvtm/aLMPbsIBNUlzaxsICVZEY18VcnBOV0V5WwRhVRd4UnEBDGFddAJ4WSUJUn0GZhN+cQRHBFFSUEx/VE9FLwcgSgB3WUF6KQRXEHoyAnhIVGlxBHRTHFVmVUNBUUU9";
    std::array<char,225> text{};
    const auto cn=a.combined_der(combined);
    expect(cn&&*cn==combined.size()&&combined[79]==1,"exact combined DER export");
    const auto cbn=a.combined_base64(text);
    expect(cbn&&std::string_view(text.data(),*cbn)==combined_text,"exact combined base64");
    const auto on=a.official_identity(UINT64_MAX,text);
    expect(on&&std::string_view(text.data(),*on)==official_text,"exact official export");
    std::array<char,225> guarded{};guarded.fill('x');
    const auto guard=guarded;
    expect(!a.official_identity(UINT64_MAX,std::span{guarded}.first(*on-1))&&guarded==guard,
        "official short output unchanged");
    expect(!a.combined_base64(std::span{guarded}.first(*cbn-1))&&guarded==guard,
        "combined short output unchanged");
    Identity roundtrip;
    IdentityOffsets roundtrip_offsets{};
    const auto zero_length=a.official_identity(0,text);
    expect(zero_length&&roundtrip.import_identity_string(
        std::string_view(text.data(),*zero_length),roundtrip_offsets)&&
        roundtrip_offsets.valid==0&&roundtrip.public_point(parsed)&&parsed==pa,
        "zero-offset official roundtrip");
    const auto large_length=a.official_identity(UINT64_MAX,text);
    expect(large_length&&roundtrip.import_identity_string(
        std::string_view(text.data(),*large_length),roundtrip_offsets)&&
        roundtrip_offsets.valid==UINT64_MAX&&roundtrip.public_point(parsed)&&parsed==pa,
        "maximum-offset official roundtrip");
    const auto private_length=a.private_base64(text);
    expect(private_length&&std::string_view(text.data(),*private_length)==private_text,"private base64 exact");
    const auto public_length=a.public_base64(text);
    expect(public_length&&std::string_view(text.data(),*public_length)==public_text,"public base64 exact");
    std::array<char,15> small_text{};small_text.fill('x');
    const auto text_canary=small_text;
    expect(!a.private_base64(small_text)&&small_text==text_canary,"base64 short output unchanged");
    IdentityOffsets offsets{};
    expect(imported.import_identity_string(private_text,offsets,42,12)&&
        offsets.valid==42&&offsets.last_checked==42&&imported.public_point(parsed)&&parsed==pa,
        "plain base64 and offset normalization");
    expect(imported.import_identity_string("MAoD AgbA\r\nAgEgAgEB",offsets,12,42)&&
        offsets.valid==12&&offsets.last_checked==42,"managed base64 whitespace");
    expect(imported.import_identity_string(combined_text,offsets)&&
        imported.public_point(parsed)&&parsed==pa,"combined base64");
    expect(imported.import_identity_string(official_text,offsets,1,2)&&
        offsets.valid==UINT64_MAX&&offsets.last_checked==UINT64_MAX&&
        imported.public_point(parsed)&&parsed==pa,"official obfuscated identity and offset");
    for(const auto bad:{std::string_view(""),std::string_view("MAoDAgbAAgEgAgE!"),
        std::string_view("MAoDAgbAAgEgAgE"),std::string_view("MAoDAgbAAgEgAg=="),
        std::string_view("1VAAAA"),std::string_view("18446744073709551616VAAAA"),
        public_text}){
        expect(!imported.import_identity_string(bad,offsets,5,6)&&!imported.ready()&&
            offsets.valid==0&&offsets.last_checked==0,"invalid identity text resets state");
    }
    std::array<char,513> oversized{};oversized.fill('A');
    expect(!imported.import_identity_string(std::string_view(oversized.data(),oversized.size()),offsets),
        "oversized identity rejected");
    // Independent SHA1(public base64 + decimal offset) known answers.
    expect(a.security_level(0)==4&&a.security_level(1)==1&&a.security_level(2)==0&&
        a.security_level(9)==5&&a.security_level(56)==6&&a.security_level(184)==9&&a.security_level(UINT64_MAX)==1,
        "security level exact LSB-first vectors");
    using Search=SecuritySearchStatus;
    IdentityOffsets search{};
    auto result=a.improve_security(search,4,0);
    expect(result.status==Search::reached&&result.level==4&&result.attempts==0,
        "already sufficient security");
    result=a.improve_security(search,5,0);
    expect(result.status==Search::budget_exhausted&&result.attempts==0&&search.last_checked==0,
        "zero budget");
    result=a.improve_security(search,5,4);
    expect(result.status==Search::budget_exhausted&&result.level==4&&result.attempts==4&&
        search.valid==0&&search.last_checked==4,"bounded partial search");
    std::stop_source cancellation;cancellation.request_stop();
    result=a.improve_security(search,5,6,cancellation.get_token());
    expect(result.status==Search::cancelled&&result.attempts==0&&search.last_checked==4&&search.valid==0,
        "pre-cancelled search preserves cursor");
    result=a.improve_security(search,5,6);
    expect(result.status==Search::reached&&result.level==5&&result.attempts==6&&
        search.valid==9&&search.last_checked==10,"resume reaches exact next offset");
    result=a.improve_security(search,9,175);
    expect(result.status==Search::reached&&result.level==9&&result.attempts==175&&
        search.valid==184&&search.last_checked==185,"higher target deterministic improvement");
    expect(a.improve_security(search,161,0).status==Search::invalid&&
        a.improve_security(search,9,Identity::max_security_attempts+1).status==Search::invalid,
        "invalid target or budget rejected");
    IdentityOffsets final_offset{UINT64_MAX,UINT64_MAX};
    result=a.improve_security(final_offset,2,2);
    expect(result.status==Search::offset_exhausted&&result.attempts==1&&
        final_offset.last_checked==UINT64_MAX,"offset exhaustion does not wrap");
    Identity empty;
    expect(!empty.security_level(0)&&empty.improve_security(search,1,1).status==Search::invalid,
        "no key cannot score or improve");
    expect(b.generate()&&b.public_point(pb)&&pb!=pa,"generated identity");
    const auto random_length=b.official_identity(1234,text);
    expect(random_length&&roundtrip.import_identity_string(
        std::string_view(text.data(),*random_length),roundtrip_offsets)&&
        roundtrip_offsets.valid==1234&&roundtrip_offsets.last_checked==1234&&
        roundtrip.public_point(parsed)&&parsed==pb,"generated key official roundtrip");
    SharedSecret ab{},ba{};
    expect(a.legacy_shared_secret(pb,ab)&&b.legacy_shared_secret(pa,ba)&&ab==ba,"ECDH agreement");
    auto invalid=pb;invalid.fill(0);
    expect(!a.legacy_shared_secret(invalid,ba)&&ba==SharedSecret{},"invalid point rejected");
    std::array<std::uint8_t,4> data{1,2,3,4};
    std::array<std::uint8_t,72> sig{};
    const auto length=a.sign(data,sig);
    expect(length&&Identity::verify(pa,data,std::span{sig}.first(*length)),"ECDSA verify");
    expect(!Identity::verify(pb,data,std::span{sig}.first(*length)),"wrong key");
    auto modified_signature=sig;modified_signature[0]^=1;
    expect(!Identity::verify(pa,data,std::span{modified_signature}.first(*length)),"invalid signature DER tag");
    expect(!Identity::verify(pa,data,std::span{sig}.first(*length-1)),"truncated signature");
    data[0]^=1;expect(!Identity::verify(pa,data,std::span{sig}.first(*length)),"modified data");
    a.reset();expect(!a.ready()&&!a.public_point(pa)&&!a.sign(data,sig),"reset");
}
#ifdef __linux__
void persistent_test_identities()
{
    struct TemporaryStore {
        char path[40]="/tmp/mssv-test-identity-XXXXXX";
        TemporaryStore(){expect(mkdtemp(path)!=nullptr,"private identity test directory");}
        ~TemporaryStore(){
            std::error_code ignore;
            std::filesystem::remove_all(path,ignore);
        }
    } dir;
    using Result=TestIdentityStatus;
    Identity first,reopened,other;
    IdentityOffsets original{},restored{},secondary{};
    expect(open_test_identity(dir.path,"test-bot-01",first,original)==Result::created,
        "create persistent bot identity");
    expect(open_test_identity(dir.path,"test-bot-01",reopened,restored)==Result::loaded,
        "reload persistent bot identity");
    expect(open_test_identity(dir.path,"test-bot-02",other,secondary)==Result::created,
        "create a second bot identity");
    ClientUid first_uid{},restored_uid{},other_uid{};
    expect(first.uid(first_uid)&&reopened.uid(restored_uid)&&other.uid(other_uid)&&
        first_uid==restored_uid&&first_uid!=other_uid&&original.valid==restored.valid&&
        first.security_level(original.valid).value_or(0)>=8,
        "reuse the key and security offset with distinct identities per bot");
    expect(open_test_identity(dir.path,"../escape",other,secondary)==Result::unavailable,
        "reject an invalid bot ID");
    using test_identity_detail::File;
    const auto path=std::filesystem::path(dir.path)/"test-bot-01.identity";
    struct stat status{};
    expect(stat(path.c_str(),&status)==0&&(status.st_mode&0777)==0600,"private key file permissions");
    expect(chmod(path.c_str(),0644)==0&&
        open_test_identity(dir.path,"test-bot-01",reopened,restored)==Result::unavailable&&
        chmod(path.c_str(),0600)==0&&
        open_test_identity(dir.path,"test-bot-01",reopened,restored)==Result::loaded&&
        reopened.uid(restored_uid)&&restored_uid==first_uid,"reject unsafe permissions without rotating a stored key");
    const File broken(open(path.c_str(),O_WRONLY|O_TRUNC|O_CLOEXEC));
    expect(broken.value>=0&&write(broken.value,"corrupt\n",8)==8&&
        open_test_identity(dir.path,"test-bot-01",reopened,restored)==Result::unavailable&&
        stat(path.c_str(),&status)==0&&status.st_size==8,
        "reject a corrupt stored key without replacing it");
}
#endif
}
int main()
{
    try{
        handshake_fields();
        exercise();
#ifdef __linux__
        persistent_test_identities();
#endif
        std::cout<<"mssv identity tests: ok\n";
        return 0;
    }catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
}
