// TSLib contributors. Licensed under OSL-3.0.
#pragma once
#include "mssv/ts_protocol_catalog.h"
#include "mssv/ts_catalog_types.h"
#include <chrono>
#include <compare>
#include <functional>
#include <stdexcept>
#include <string>
#include <string_view>

namespace mssv::ts {
struct LogId {
    std::int32_t value=0;
    auto operator<=>(const LogId&)const noexcept=default;
    [[nodiscard]] std::string text()const{return std::to_string(value);}
    [[nodiscard]] static constexpr LogId null()noexcept{return {-1};}
};
class MissingEnumCaseException:public std::logic_error {
public:
    MissingEnumCaseException(std::string_view type,std::string_view value)
        :std::logic_error("The switch does not handle the value \""+std::string(value)+"\" from \""+std::string(type)+"\"."){}
    explicit MissingEnumCaseException(std::string message):std::logic_error(std::move(message)){}
};
enum class MaxClientsKind {unlimited,inherited,limited};
enum class BookChannelType {temporary,semi_permanent,permanent};
struct MaxClients {std::uint16_t count=0;MaxClientsKind limit_kind=MaxClientsKind::unlimited;};
struct TalkPowerRequest {
    // Managed DateTime converted by the wire adapter to an explicit UTC
    // instant. No local timezone conversion inside the protocol model.
    std::chrono::sys_time<std::chrono::milliseconds> time{};
    std::string message;
};
}
template<> struct std::hash<mssv::ts::LogId>{
    std::size_t operator()(mssv::ts::LogId v)const noexcept{return std::hash<std::int32_t>{}(v.value);}
};
