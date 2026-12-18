// Licensed under the Open Software License v. 3.0.
// Legacy P-256 identity operations follow TSLib/Full/TsCrypt.cs.
#include "mssv/ts_identity.h"
#include <openssl/bn.h>
#include <openssl/core_names.h>
#include <openssl/crypto.h>
#include <openssl/ec.h>
#include <openssl/evp.h>
#include <openssl/param_build.h>
#include <openssl/params.h>
#include <algorithm>
#include <charconv>
#include <bit>
#include <limits>
#include <memory>

namespace mssv::ts {
namespace {
template<class T,void(*Free)(T*)> using Owner=std::unique_ptr<T,decltype(Free)>;
using Key=Owner<EVP_PKEY,EVP_PKEY_free>;
using KeyCtx=Owner<EVP_PKEY_CTX,EVP_PKEY_CTX_free>;
constexpr std::size_t max_signed_data=1024u*1024u;

Key from_point(const PublicPoint& point,const BIGNUM* scalar=nullptr) noexcept
{
    Key result(nullptr,EVP_PKEY_free);
    if(point[0]!=4)return result;
    Owner<OSSL_PARAM_BLD,OSSL_PARAM_BLD_free> b(OSSL_PARAM_BLD_new(),OSSL_PARAM_BLD_free);
    if(!b || OSSL_PARAM_BLD_push_utf8_string(b.get(),OSSL_PKEY_PARAM_GROUP_NAME,"prime256v1",0)!=1 ||
        OSSL_PARAM_BLD_push_octet_string(b.get(),OSSL_PKEY_PARAM_PUB_KEY,point.data(),point.size())!=1 ||
        (scalar && OSSL_PARAM_BLD_push_BN(b.get(),OSSL_PKEY_PARAM_PRIV_KEY,scalar)!=1))return result;
    Owner<OSSL_PARAM,OSSL_PARAM_free> params(OSSL_PARAM_BLD_to_param(b.get()),OSSL_PARAM_free);
    KeyCtx ctx(EVP_PKEY_CTX_new_from_name(nullptr,"EC",nullptr),EVP_PKEY_CTX_free);
    EVP_PKEY* raw=nullptr;
    if(!params || !ctx || EVP_PKEY_fromdata_init(ctx.get())!=1)return result;
    const auto ok=EVP_PKEY_fromdata(ctx.get(),&raw,scalar?EVP_PKEY_KEYPAIR:EVP_PKEY_PUBLIC_KEY,params.get());
    result.reset(raw);
    if(ok!=1 || !result)return Key(nullptr,EVP_PKEY_free);
    KeyCtx check(EVP_PKEY_CTX_new(result.get(),nullptr),EVP_PKEY_CTX_free);
    if(!check || EVP_PKEY_public_check(check.get())!=1 ||
        (scalar && EVP_PKEY_pairwise_check(check.get())!=1))return Key(nullptr,EVP_PKEY_free);
    return result;
}
bool hash1(std::span<const std::uint8_t> input,SharedSecret& out) noexcept
{
    unsigned n=0;
    return EVP_Digest(input.data(),input.size(),out.data(),&n,EVP_sha1(),nullptr)==1 && n==out.size();
}
// Bound both encoding layers. Maximum combined DER is 114 bytes, hence
// 152 base64 bytes and 204 outer base64 bytes. EVP_DecodeBlock writes the
// padded length (153 bytes at most), even when the last quartet has padding.
constexpr std::size_t max_der_base64=152;
constexpr std::size_t max_outer_base64=204;
constexpr std::size_t max_identity_text=512;
template<std::size_t N> struct SecretBytes {
    std::array<std::uint8_t,N> bytes{};
    ~SecretBytes(){OPENSSL_cleanse(bytes.data(),bytes.size());}
};
int base64_value(std::uint8_t c) noexcept
{
    if(c>='A'&&c<='Z')return c-'A';
    if(c>='a'&&c<='z')return c-'a'+26;
    if(c>='0'&&c<='9')return c-'0'+52;
    if(c=='+')return 62;
    if(c=='/')return 63;
    return -1;
}
std::optional<std::size_t> decode_base64(std::string_view input,std::span<std::uint8_t> out,
    std::size_t limit,bool whitespace) noexcept
{
    if(input.empty()||input.size()>max_identity_text||limit>max_outer_base64)return std::nullopt;
    SecretBytes<max_outer_base64> normalized;
    std::size_t n=0;
    for(const auto ch:input){
        if(whitespace&&(ch==' '||ch=='\t'||ch=='\r'||ch=='\n'))continue;
        if(n==limit)return std::nullopt;
        normalized.bytes[n++]=static_cast<std::uint8_t>(ch);
    }
    if(n==0||n%4!=0||out.size()<n/4*3)return std::nullopt;
    const auto& b=normalized.bytes;
    const std::size_t pad=b[n-1]=='='?(b[n-2]=='='?2:1):0;
    for(std::size_t i=0;i<n-pad;++i)if(base64_value(b[i])<0)return std::nullopt;
    // Reject nonzero unused bits rather than accepting multiple spellings.
    if((pad==2&&(base64_value(b[n-3])&15)!=0)||
       (pad==1&&(base64_value(b[n-2])&3)!=0))return std::nullopt;
    const auto decoded=EVP_DecodeBlock(out.data(),b.data(),static_cast<int>(n));
    if(decoded<0||static_cast<std::size_t>(decoded)!=n/4*3)return std::nullopt;
    return static_cast<std::size_t>(decoded)-pad;
}
std::optional<std::size_t> encode_base64(std::span<const std::uint8_t> input,
    std::span<char> out) noexcept
{
    if(input.empty()||input.size()>max_der_base64)return std::nullopt;
    const auto length=(input.size()+2)/3*4;
    if(out.size()<length)return std::nullopt;
    SecretBytes<max_outer_base64+1> encoded;
    if(EVP_EncodeBlock(encoded.bytes.data(),input.data(),static_cast<int>(input.size()))!=
        static_cast<int>(length))return std::nullopt;
    std::copy_n(encoded.bytes.begin(),length,out.begin());
    return length;
}
constexpr std::string_view identity_obfuscation_key=
    "b9dfaa7bee6ac57ac7b65f1094a1c155e747327bc2fe5d51c512023fe54a280201004e90ad1daaae1075d53b7d571c30e063b5a62a4a017bb394833aa0983e6e";
static_assert(identity_obfuscation_key.size()>=100);
// Managed HashItInternal treats a zero requested length as the full remaining
// tail, including when its first byte is zero.
bool xor_official_prefix(std::span<std::uint8_t> bytes) noexcept
{
    if(bytes.size()<20)return false;
    const auto tail=bytes.subspan(20);
    const auto zero=std::find(tail.begin(),tail.end(),0);
    const auto prefix=static_cast<std::size_t>(zero-tail.begin());
    SecretBytes<20> digest;
    if(!hash1(tail.first(prefix==0?tail.size():prefix),digest.bytes))return false;
    for(std::size_t i=0;i<20;++i)bytes[i]^=digest.bytes[i];
    return true;
}
void xor_official_key(std::span<std::uint8_t> bytes) noexcept
{
    for(std::size_t i=0;i<std::min<std::size_t>(100,bytes.size());++i)
        bytes[i]^=static_cast<std::uint8_t>(identity_obfuscation_key[i]);
}
// Reuse a public-key prefix; decimal offsets use at most 20 ASCII digits.
using SecurityBuffer=std::array<char,128>;
std::optional<unsigned> score_security(SecurityBuffer& input,std::size_t prefix,
    std::uint64_t offset) noexcept
{
    const auto number=std::to_chars(input.data()+prefix,input.data()+input.size(),offset);
    if(number.ec!=std::errc{})return std::nullopt;
    const auto size=static_cast<std::size_t>(number.ptr-input.data());
    SharedSecret digest{};
    if(!hash1(std::span<const std::uint8_t>(
        reinterpret_cast<const std::uint8_t*>(input.data()),size),digest))return std::nullopt;
    unsigned level=0;
    for(const auto byte:digest){
        if(byte==0){level+=8;continue;}
        return level+static_cast<unsigned>(std::countr_zero(static_cast<unsigned>(byte)));
    }
    return level;
}
// P-256 coordinates fit short-form DER integers. Positive and minimal.
std::size_t integer(std::span<const std::uint8_t,32> v,std::uint8_t* out) noexcept
{
    std::size_t start=0;
    while(start+1<v.size() && v[start]==0)++start;
    const bool pad=(v[start]&0x80u)!=0;
    out[0]=2;out[1]=static_cast<std::uint8_t>(v.size()-start+(pad?1:0));
    if(pad)out[2]=0;
    std::copy(v.begin()+start,v.end(),out+2+(pad?1:0));
    return 2+out[1];
}
// All supported identity sequences fit a single-byte DER length.
class DerReader {
public:
    explicit DerReader(std::span<const std::uint8_t> data) noexcept : data_(data) {}
    [[nodiscard]] std::optional<std::span<const std::uint8_t>> field(std::uint8_t tag) noexcept
    {
        if(data_.size()<2 || data_[0]!=tag || data_[1]>=128 || data_[1]>data_.size()-2)
            return std::nullopt;
        const auto n=static_cast<std::size_t>(data_[1]);
        const auto result=data_.subspan(2,n);
        data_=data_.subspan(n+2);
        return result;
    }
    [[nodiscard]] bool empty() const noexcept {return data_.empty();}
    [[nodiscard]] bool integer32(std::span<std::uint8_t,32> out) noexcept
    {
        auto f=field(2);
        if(!f || f->empty() || (f->front()&0x80u)!=0 || f->size()>33)return false;
        if(f->size()>1 && f->front()==0){
            if(((*f)[1]&0x80u)==0)return false; // nonminimal
            *f=f->subspan(1);
        }
        if(f->size()>out.size())return false;
        std::fill(out.begin(),out.end(),0);
        std::copy(f->begin(),f->end(),out.end()-f->size());
        return true;
    }
private:
    std::span<const std::uint8_t> data_;
};
struct ParsedIdentity {
    std::uint8_t kind=0;
    PublicPoint point{};
    std::array<std::uint8_t,32> scalar{};
    ~ParsedIdentity(){OPENSSL_cleanse(scalar.data(),scalar.size());}
};
bool parse_der(std::span<const std::uint8_t> der,ParsedIdentity& out) noexcept
{
    if(der.size()>127)return false;
    DerReader outer(der);
    const auto seq=outer.field(0x30);
    if(!seq || !outer.empty())return false;
    DerReader body(*seq);
    const auto bits=body.field(3);
    const auto size=body.field(2);
    if(!bits || bits->size()!=2 || !size || size->size()!=1 || size->front()!=32)return false;
    out.kind=(*bits)[1];
    if(out.kind==0xc0){
        if((*bits)[0]!=6 || !body.integer32(out.scalar))return false;
    }else if(out.kind==0 || out.kind==0x80){
        if((*bits)[0]!=7)return false;
        out.point[0]=4;
        if(!body.integer32(std::span<std::uint8_t,32>(out.point.data()+1,32)) ||
            !body.integer32(std::span<std::uint8_t,32>(out.point.data()+33,32)))return false;
        if(out.kind==0x80 && !body.integer32(out.scalar))return false;
    }else return false;
    return body.empty();
}
}
Identity::~Identity() noexcept {reset();}
void Identity::reset() noexcept {EVP_PKEY_free(key_);key_=nullptr;}
bool Identity::generate() noexcept
{
    reset();
    key_=EVP_PKEY_Q_keygen(nullptr,nullptr,"EC","prime256v1");
    return key_!=nullptr;
}
bool Identity::generate_with_default_security(IdentityOffsets& offsets) noexcept
{
    constexpr unsigned default_security_level=8;
    offsets={};
    if(generate()&&improve_security(offsets,default_security_level,max_security_attempts).status==
        SecuritySearchStatus::reached)
        return true;
    reset();
    offsets={};
    return false;
}
bool Identity::import_scalar(std::span<const std::uint8_t,32> scalar) noexcept
{
    reset();
    Owner<BIGNUM,BN_clear_free> d(BN_secure_new(),BN_clear_free);
    Owner<EC_GROUP,EC_GROUP_free> group(EC_GROUP_new_by_curve_name(NID_X9_62_prime256v1),EC_GROUP_free);
    Owner<BN_CTX,BN_CTX_free> ctx(BN_CTX_secure_new(),BN_CTX_free);
    if(!d || !group || !ctx || !BN_bin2bn(scalar.data(),32,d.get()))return false;
    BN_set_flags(d.get(),BN_FLG_CONSTTIME);
    const auto* order=EC_GROUP_get0_order(group.get());
    if(!order || BN_is_zero(d.get()) || BN_cmp(d.get(),order)>=0)return false;
    Owner<EC_POINT,EC_POINT_free> p(EC_POINT_new(group.get()),EC_POINT_free);
    PublicPoint bytes{};
    if(!p || EC_POINT_mul(group.get(),p.get(),d.get(),nullptr,nullptr,ctx.get())!=1 ||
        EC_POINT_point2oct(group.get(),p.get(),POINT_CONVERSION_UNCOMPRESSED,bytes.data(),bytes.size(),ctx.get())!=bytes.size())return false;
    auto key=from_point(bytes,d.get());
    key_=key.release();
    return key_!=nullptr;
}
bool Identity::import_private_der(std::span<const std::uint8_t> der) noexcept
{
    reset();ParsedIdentity parsed;
    if(!parse_der(der,parsed) || parsed.kind==0 || !import_scalar(parsed.scalar))return false;
    if(parsed.kind==0x80){
        PublicPoint actual{};
        if(!public_point(actual) || actual!=parsed.point){reset();return false;}
    }
    return true;
}
bool Identity::parse_public_der(std::span<const std::uint8_t> der,PublicPoint& out) noexcept
{
    out.fill(0);ParsedIdentity parsed;
    if(!parse_der(der,parsed) || parsed.kind!=0 || !from_point(parsed.point))return false;
    out=parsed.point;return true;
}
std::optional<std::size_t> Identity::private_der(std::span<std::uint8_t> out) const noexcept
{
    if(!key_)return std::nullopt;
    BIGNUM* raw=nullptr;
    const auto ok=EVP_PKEY_get_bn_param(key_,OSSL_PKEY_PARAM_PRIV_KEY,&raw);
    Owner<BIGNUM,BN_clear_free> d(raw,BN_clear_free);
    if(ok!=1 || !d)return std::nullopt;
    struct Scratch {
        std::array<std::uint8_t,32> scalar{};
        std::array<std::uint8_t,44> der{};
        ~Scratch(){OPENSSL_cleanse(scalar.data(),scalar.size());OPENSSL_cleanse(der.data(),der.size());}
    } scratch;
    if(BN_bn2binpad(d.get(),scratch.scalar.data(),32)!=32)return std::nullopt;
    auto& der=scratch.der;
    der[0]=0x30;der[2]=3;der[3]=2;der[4]=6;der[5]=0xc0;der[6]=2;der[7]=1;der[8]=32;
    const auto n=9+integer(scratch.scalar,der.data()+9);
    der[1]=static_cast<std::uint8_t>(n-2);
    if(out.size()<n)return std::nullopt;
    std::copy_n(der.begin(),n,out.begin());return n;
}
std::optional<std::size_t> Identity::private_base64(std::span<char> out) const noexcept
{
    SecretBytes<44> der;
    const auto n=private_der(der.bytes);
    if(!n)return std::nullopt;
    return encode_base64(std::span{der.bytes}.first(*n),out);
}
std::optional<std::size_t> Identity::combined_der(std::span<std::uint8_t> out) const noexcept
{
    SecretBytes<114> combined;
    SecretBytes<44> private_part;
    auto& der=combined.bytes;
    const auto pn=public_der(der);
    const auto sn=private_der(private_part.bytes);
    if(!pn||!sn)return std::nullopt;
    // Both sequences share the same 9-byte prefix. Retain the public
    // coordinates and append only the private integer TLV.
    const auto n=*pn+*sn-9;
    if(n>der.size()||out.size()<n)return std::nullopt;
    std::copy(private_part.bytes.begin()+9,private_part.bytes.begin()+*sn,der.begin()+*pn);
    der[1]=static_cast<std::uint8_t>(n-2);
    der[5]=0x80;
    std::copy_n(der.begin(),n,out.begin());
    return n;
}
std::optional<std::size_t> Identity::combined_base64(std::span<char> out) const noexcept
{
    SecretBytes<114> der;
    const auto n=combined_der(der.bytes);
    if(!n)return std::nullopt;
    return encode_base64(std::span{der.bytes}.first(*n),out);
}
std::optional<std::size_t> Identity::official_identity(std::uint64_t offset,std::span<char> out) const noexcept
{
    SecretBytes<max_der_base64> inner;
    const auto n=combined_base64(std::span<char>(
        reinterpret_cast<char*>(inner.bytes.data()),inner.bytes.size()));
    if(!n)return std::nullopt;
    auto bytes=std::span{inner.bytes}.first(*n);
    // Invert the import operations in reverse order. The prefix hash
    // does not modify the tail from which it is derived.
    xor_official_key(bytes);
    if(!xor_official_prefix(bytes))return std::nullopt;
    std::array<char,20> decimal{};
    const auto number=std::to_chars(decimal.data(),decimal.data()+decimal.size(),offset);
    if(number.ec!=std::errc{})return std::nullopt;
    const auto prefix=static_cast<std::size_t>(number.ptr-decimal.data());
    const auto length=(*n+2)/3*4;
    if(out.size()<prefix+1+length)return std::nullopt;
    if(!encode_base64(bytes,out.subspan(prefix+1,length)))return std::nullopt;
    std::copy_n(decimal.begin(),prefix,out.begin());
    out[prefix]='V';
    return prefix+1+length;
}
std::optional<std::size_t> Identity::public_base64(std::span<char> out) const noexcept
{
    PublicKeyDer der{};
    const auto n=public_der(der);
    if(!n)return std::nullopt;
    return encode_base64(std::span{der}.first(*n),out);
}
bool Identity::import_identity_string(std::string_view encoded,IdentityOffsets& offsets,
    std::uint64_t valid,std::uint64_t last_checked) noexcept
{
    reset();offsets={};
    if(encoded.empty()||encoded.size()>max_identity_text)return false;
    SecretBytes<153> der;
    // Official format is a decimal offset followed by V and base64. A plain
    // base64 key can also contain V; only a nonempty all-digit prefix qualifies.
    const auto delimiter=encoded.find('V');
    const bool official=delimiter!=std::string_view::npos&&delimiter!=0&&
        std::all_of(encoded.begin(),encoded.begin()+delimiter,[](char c){return c>='0'&&c<='9';});
    if(official){
        if(delimiter>20)return false;
        std::uint64_t offset=0;
        const auto conversion=std::from_chars(encoded.data(),encoded.data()+delimiter,offset);
        if(conversion.ec!=std::errc{}||conversion.ptr!=encoded.data()+delimiter)return false;
        SecretBytes<153> obfuscated;
        const auto n=decode_base64(encoded.substr(delimiter+1),obfuscated.bytes,max_outer_base64,false);
        if(!n||*n<20)return false;
        auto& b=obfuscated.bytes;
        auto bytes=std::span{b}.first(*n);
        if(!xor_official_prefix(bytes))return false;
        xor_official_key(bytes);
        const auto decoded=decode_base64(
            std::string_view(reinterpret_cast<const char*>(b.data()),*n),der.bytes,max_der_base64,false);
        if(!decoded||!import_private_der(std::span{der.bytes}.first(*decoded)))return false;
        offsets={offset,offset};
        return true;
    }
    const auto decoded=decode_base64(encoded,der.bytes,max_der_base64,true);
    if(!decoded||!import_private_der(std::span{der.bytes}.first(*decoded)))return false;
    offsets={valid,std::max(valid,last_checked)};
    return true;
}
std::optional<unsigned> Identity::security_level(std::uint64_t offset) const noexcept
{
    SecurityBuffer input{};
    const auto n=public_base64(std::span{input}.first(108));
    if(!n)return std::nullopt;
    return score_security(input,*n,offset);
}
SecuritySearchResult Identity::improve_security(IdentityOffsets& offsets,unsigned target,
    std::size_t max_attempts,std::stop_token stop) const noexcept
{
    using Status=SecuritySearchStatus;
    if(!ready()||target>160||max_attempts>max_security_attempts)return {Status::invalid,0,0};
    if(stop.stop_requested())return {Status::cancelled,0,0};
    SecurityBuffer input{};
    const auto n=public_base64(std::span{input}.first(108));
    if(!n)return {Status::crypto_error,0,0};
    const auto initial=score_security(input,*n,offsets.valid);
    if(!initial)return {Status::crypto_error,0,0};
    auto best=*initial;
    offsets.last_checked=std::max(offsets.valid,offsets.last_checked);
    if(best>=target)return {Status::reached,best,0};
    for(std::size_t attempts=0;attempts<max_attempts;++attempts){
        if(stop.stop_requested())return {Status::cancelled,best,attempts};
        const auto candidate=offsets.last_checked;
        const auto level=score_security(input,*n,candidate);
        if(!level)return {Status::crypto_error,best,attempts};
        if(*level>best){best=*level;offsets.valid=candidate;}
        const bool exhausted=candidate==std::numeric_limits<std::uint64_t>::max();
        if(!exhausted)++offsets.last_checked;
        if(best>=target)return {Status::reached,best,attempts+1};
        if(exhausted)return {Status::offset_exhausted,best,attempts+1};
    }
    return {Status::budget_exhausted,best,max_attempts};
}
bool Identity::public_point(PublicPoint& out) const noexcept
{
    out.fill(0);std::size_t n=0;
    if(!key_ || EVP_PKEY_get_octet_string_param(key_,OSSL_PKEY_PARAM_PUB_KEY,out.data(),out.size(),&n)!=1 ||
        n!=out.size() || out[0]!=4){out.fill(0);return false;}
    return true;
}
std::optional<std::size_t> Identity::public_der(std::span<std::uint8_t> out) const noexcept
{
    PublicPoint p{};PublicKeyDer der{};
    if(!public_point(p))return std::nullopt;
    // SEQUENCE(BIT STRING 7 unused bits, INTEGER 32, INTEGER x, INTEGER y)
    der[0]=0x30;der[2]=3;der[3]=2;der[4]=7;der[5]=0;der[6]=2;der[7]=1;der[8]=32;
    auto n=std::size_t{9};
    n+=integer(std::span<const std::uint8_t,32>(p.data()+1,32),der.data()+n);
    n+=integer(std::span<const std::uint8_t,32>(p.data()+33,32),der.data()+n);
    der[1]=static_cast<std::uint8_t>(n-2);
    if(out.size()<n)return std::nullopt;
    std::copy_n(der.begin(),n,out.begin());return n;
}
bool Identity::uid(ClientUid& out) const noexcept
{
    out.fill(0);std::array<char,108> base64{};
    const auto len=public_base64(base64);
    SharedSecret sha{};
    if(!len || !hash1(std::span<const std::uint8_t>(
        reinterpret_cast<const std::uint8_t*>(base64.data()),*len),sha))return false;
    std::array<unsigned char,29> encoded{};
    if(EVP_EncodeBlock(encoded.data(),sha.data(),static_cast<int>(sha.size()))!=28)return false;
    std::copy_n(encoded.begin(),out.size(),out.begin());return true;
}
bool Identity::legacy_shared_secret(const PublicPoint& peer,SharedSecret& out) const noexcept
{
    out.fill(0);if(!key_)return false;
    auto public_key=from_point(peer);KeyCtx ctx(EVP_PKEY_CTX_new(key_,nullptr),EVP_PKEY_CTX_free);
    if(!public_key || !ctx || EVP_PKEY_derive_init(ctx.get())!=1 ||
        EVP_PKEY_derive_set_peer(ctx.get(),public_key.get())!=1)return false;
    std::array<std::uint8_t,32> raw{};std::size_t n=raw.size();
    const bool ok=EVP_PKEY_derive(ctx.get(),raw.data(),&n)==1 && n==raw.size() && hash1(raw,out);
    OPENSSL_cleanse(raw.data(),raw.size());
    if(!ok)out.fill(0);
    return ok;
}
std::optional<std::size_t> Identity::sign(std::span<const std::uint8_t> data,
    std::span<std::uint8_t> signature) const noexcept
{
    if(!key_ || data.size()>max_signed_data)return std::nullopt;
    Owner<EVP_MD_CTX,EVP_MD_CTX_free> ctx(EVP_MD_CTX_new(),EVP_MD_CTX_free);
    std::size_t n=0;
    if(!ctx || EVP_DigestSignInit(ctx.get(),nullptr,EVP_sha256(),nullptr,key_)!=1 ||
        EVP_DigestSign(ctx.get(),nullptr,&n,data.data(),data.size())!=1 || signature.size()<n ||
        EVP_DigestSign(ctx.get(),signature.data(),&n,data.data(),data.size())!=1)return std::nullopt;
    return n;
}
bool Identity::verify(const PublicPoint& peer,std::span<const std::uint8_t> data,
    std::span<const std::uint8_t> signature) noexcept
{
    if(data.size()>max_signed_data || signature.empty() || signature.size()>72)return false;
    auto key=from_point(peer);
    Owner<EVP_MD_CTX,EVP_MD_CTX_free> ctx(EVP_MD_CTX_new(),EVP_MD_CTX_free);
    return key && ctx && EVP_DigestVerifyInit(ctx.get(),nullptr,EVP_sha256(),nullptr,key.get())==1 &&
        EVP_DigestVerify(ctx.get(),signature.data(),signature.size(),data.data(),data.size())==1;
}
} // namespace mssv::ts
