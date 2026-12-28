// TSLib contributors. Licensed under OSL-3.0.
// Owning connection configuration; identity, signed version and hashes
// are retained for the entire asynchronous attempt.
#pragma once
#include "mssv/ts_identity.h"
#include "mssv/ts_version_catalog.h"
#include "mssv/ts_client_commands.h"
#include "mssv/ts_helper_values.h"
#include "mssv/native_json.h"
#include <openssl/crypto.h>
#include <openssl/evp.h>
#include <memory>
#include <utility>
namespace mssv::ts {
class NativePassword {
    std::string hash_;
    explicit NativePassword(std::string hash):hash_(std::move(hash)){}
public:
    NativePassword()=default;
    NativePassword(const NativePassword&)=delete;
    NativePassword& operator=(const NativePassword&)=delete;
    NativePassword(NativePassword&& other):hash_(other.hash_){other.clear();}
    NativePassword& operator=(NativePassword&& other){
        if(this!=&other){clear();hash_=other.hash_;other.clear();}return *this;
    }
    ~NativePassword(){clear();}
    void clear()noexcept{if(!hash_.empty())OPENSSL_cleanse(hash_.data(),hash_.size());hash_.clear();}
    std::string_view hash()const noexcept{return hash_;}
    static std::optional<NativePassword> from_hash(std::string_view hash){
        if(hash.empty())return NativePassword{};
        if(hash.size()!=28||hash.back()!='=')return {};
        auto digit=[](char c){if(c>='A'&&c<='Z')return c-'A';if(c>='a'&&c<='z')return c-'a'+26;
            if(c>='0'&&c<='9')return c-'0'+52;
            if(c=='+')return 62;
            if(c=='/')return 63;
            return -1;
        };
        for(std::size_t i=0;i<27;++i)if(digit(hash[i])<0)return {};
        if(digit(hash[26])&3)return {};
        return NativePassword(std::string(hash));
    }
    static std::optional<NativePassword> from_plain(std::string_view plain){
        if(plain.empty())return NativePassword{};
        if(plain.size()>4096||!native_utf8_to_utf16(plain))return {};
        std::array<unsigned char,20> digest{};std::array<unsigned char,29> encoded{};
        struct Wipe{std::span<unsigned char> data;~Wipe(){OPENSSL_cleanse(data.data(),data.size());}} a{digest},b{encoded};
        unsigned n=0;if(EVP_Digest(plain.data(),plain.size(),digest.data(),&n,EVP_sha1(),nullptr)!=1||n!=digest.size())return {};
        if(EVP_EncodeBlock(encoded.data(),digest.data(),static_cast<int>(digest.size()))!=28)return {};
        return NativePassword(std::string(reinterpret_cast<const char*>(encoded.data()),28));
    }
};
struct NativeConnectionData{
    std::string address;LogId log_id=LogId::null();
    bool valid()const noexcept{
        if(address.empty()||address.size()>1024||!valid_command_utf8(address))return false;
        for(unsigned char c:address)if(c<=32||c==127)return false;
        return true;
    }
};
struct NativeOwnedSignedVersion{
    std::string version,platform,signature;
    explicit NativeOwnedSignedVersion(catalog::SignedVersion v):version(v.base.version),platform(v.base.platform),signature(v.sign){}
    std::optional<catalog::SignedVersion> view()const{
        auto parsed=catalog::parse_version(version,platform);if(!parsed||signature.empty())return {};
        return catalog::SignedVersion{*parsed,signature};
    }
};
struct NativeConnectionDataFull:NativeConnectionData{
    std::unique_ptr<Identity> identity;
    IdentityOffsets offsets{};
    NativeOwnedSignedVersion version{catalog::VER_LIN_3_X_X};
    std::string username="TSLibUser",default_channel;
    NativePassword server_password,channel_password;
    std::optional<ClientInitFields> init_fields()const{
        if(!valid()||!identity||!identity->ready()||username.empty()||username.size()>512||
           !valid_command_utf8(username)||!valid_command_utf8(default_channel)||!version.view())return {};
        ClientInitFields fields{};
        fields.nickname=username;fields.version=version.version;fields.platform=version.platform;
        fields.default_channel=default_channel;fields.default_channel_password_hash=channel_password.hash();
        fields.server_password_hash=server_password.hash();fields.version_sign=version.signature;fields.key_offset=offsets.valid;
        return fields;
    }
};
}
