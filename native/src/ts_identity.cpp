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
}
Identity::~Identity() noexcept {reset();}
void Identity::reset() noexcept {EVP_PKEY_free(key_);key_=nullptr;}
bool Identity::generate() noexcept
{
    reset();
    key_=EVP_PKEY_Q_keygen(nullptr,nullptr,"EC","prime256v1");
    return key_!=nullptr;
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
    out.fill(0);PublicKeyDer der{};
    const auto n=public_der(der);if(!n)return false;
    std::array<unsigned char,109> base64{};
    const auto len=EVP_EncodeBlock(base64.data(),der.data(),static_cast<int>(*n));
    SharedSecret sha{};
    if(len<=0 || !hash1(std::span{base64}.first(static_cast<std::size_t>(len)),sha))return false;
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
