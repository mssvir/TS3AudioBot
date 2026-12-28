// TSLib contributors. Licensed under OSL-3.0.
#pragma once
#include "mssv/ts_packet.h"
#include "mssv/ts_command_builder.h"
#include <array>
#include <cmath>
#include <limits>
#include <optional>
#include <string>

namespace mssv::ts {
enum class PacketKind:std::uint8_t {speech,keepalive,control};
inline std::optional<PacketKind> packet_kind(Type type)noexcept{
    switch(type){
        case Type::voice:case Type::voice_whisper:return PacketKind::speech;
        case Type::ping:case Type::pong:return PacketKind::keepalive;
        case Type::command:case Type::command_low:case Type::ack:case Type::ack_low:case Type::init1:return PacketKind::control;
    }
    return {};
}
using TrafficKinds=std::array<std::uint64_t,3>;
struct NetworkDirectionStats {
    TrafficKinds packets{},bytes{},last_second{},last_minute{};
    bool complete=true;
};
struct NetworkStatsSnapshot {
    NetworkDirectionStats sent,received;
    double ping_ms=0.,ping_deviation_ms=0.;
    std::uint64_t lost_ping_indications=0;
};
inline void add_traffic(std::uint64_t& n,std::uint64_t value)noexcept{
    n=value>std::numeric_limits<std::uint64_t>::max()-n?std::numeric_limits<std::uint64_t>::max():n+value;
}
// Caller-owned optional diagnostic recorder, serialized with transport.
// Windows are exact at supplied millisecond precision while complete.
// Full rings retain totals and expose incomplete rate windows rather than
// silently presenting an undercount. Never drives authentication or RTO.
class NetworkStats {
    struct Event {std::uint64_t time=0;std::uint16_t size=0;PacketKind kind{};};
    static constexpr std::size_t capacity=4096;
    struct Lane {
        TrafficKinds packets{},bytes{};
        std::array<Event,capacity> ring{};
        std::size_t first=0,count=0;
        std::optional<std::uint64_t> last_drop;
        void reset()noexcept{packets={};bytes={};first=count=0;last_drop.reset();}
        void prune(std::uint64_t now)noexcept{
            while(count&&now-ring[first].time>60000){first=(first+1)%capacity;--count;}
        }
        void log(PacketKind kind,std::uint16_t size,std::uint64_t now)noexcept{
            const auto k=static_cast<std::size_t>(kind);
            add_traffic(packets[k],1);add_traffic(bytes[k],size);
            prune(now);
            if(count==capacity){last_drop=ring[first].time;first=(first+1)%capacity;--count;}
            ring[(first+count)%capacity]={now,size,kind};++count;
        }
        NetworkDirectionStats snapshot(std::uint64_t now)const noexcept{
            NetworkDirectionStats s;s.packets=packets;s.bytes=bytes;
            s.complete=!last_drop||now-*last_drop>60000;
            for(std::size_t i=0;i<count;++i){
                const auto& e=ring[(first+i)%capacity];
                const auto age=now-e.time,k=static_cast<std::size_t>(e.kind);
                if(age<=60000)add_traffic(s.last_minute[k],e.size);
                if(age<=1000)add_traffic(s.last_second[k],e.size);
            }
            for(auto& n:s.last_minute)n/=60;
            return s;
        }
    };
    Lane sent_,received_;
    std::array<double,60> pings_{};
    std::size_t ping_next_=0,ping_count_=0;
    std::optional<std::uint64_t> last_time_;
    std::uint64_t lost_pings_=0;
public:
    void reset()noexcept{
        sent_.reset();received_.reset();ping_next_=ping_count_=0;last_time_.reset();lost_pings_=0;
    }
    bool log(Direction direction,Type type,std::size_t size,std::uint64_t now)noexcept{
        auto kind=packet_kind(type);
        if(!valid(direction)||!kind||!size||size>receive_buffer_limit||(last_time_&&now<*last_time_))return false;
        last_time_=now;
        auto& lane=direction==Direction::client_to_server?sent_:received_;
        lane.log(*kind,static_cast<std::uint16_t>(size),now);return true;
    }
    bool add_ping_us(std::uint64_t elapsed)noexcept{
        if(elapsed>30000000)return false;
        pings_[ping_next_]=static_cast<double>(elapsed)/1000.;
        ping_next_=(ping_next_+1)%pings_.size();
        if(ping_count_<pings_.size())++ping_count_;
        return true;
    }
    void log_lost_ping_indications(std::uint64_t count)noexcept{add_traffic(lost_pings_,count);}
    std::optional<NetworkStatsSnapshot> snapshot(std::uint64_t now)const noexcept{
        if(last_time_&&now<*last_time_)return {};
        NetworkStatsSnapshot s;
        s.sent=sent_.snapshot(now);s.received=received_.snapshot(now);
        s.lost_ping_indications=lost_pings_;
        if(ping_count_){
            s.ping_ms=pings_[(ping_next_+pings_.size()-1)%pings_.size()];
            double mean=0.;for(std::size_t i=0;i<ping_count_;++i)mean+=pings_[i];
            mean/=static_cast<double>(ping_count_);
            double squares=0.;for(std::size_t i=0;i<ping_count_;++i){auto d=pings_[i]-mean;squares+=d*d;}
            if(ping_count_>1)s.ping_deviation_ms=std::sqrt(squares/static_cast<double>(ping_count_-1));
        }
        return s;
    }
    // Packet-loss values in the managed reference are fabricated constants.
    // Require explicit measured values from the caller if sending those
    // fields. Probe indications alone are not packet-loss measurements.
    std::optional<std::string> status_answer(std::uint64_t now,
        std::optional<std::array<double,4>> measured_loss={})const{
        auto s=snapshot(now);if(!s||!s->sent.complete||!s->received.complete)return {};
        TsCommandBuilder cmd("setconnectioninfo");cmd.set_expect_response(false);
        auto round_even=[](double n){
            double floor=std::floor(n),fraction=n-floor;
            return fraction>.5||(fraction==.5&&std::fmod(floor,2.)!=0.)?floor+1.:floor;
        };
        if(!cmd.add("connection_ping",round_even(s->ping_ms))||
            !cmd.add("connection_ping_deviation",s->ping_deviation_ms))return {};
        constexpr std::array<std::string_view,3> kinds{"speech","keepalive","control"};
        auto lane=[&](std::string_view direction,const NetworkDirectionStats& d){
            for(std::size_t i=0;i<kinds.size();++i){
                const auto suffix="_"+std::string(direction)+"_"+std::string(kinds[i]);
                if(!cmd.add("connection_packets"+suffix,d.packets[i])||
                    !cmd.add("connection_bytes"+suffix,d.bytes[i])||
                    !cmd.add("connection_bandwidth_"+std::string(direction)+"_last_second_"+std::string(kinds[i]),d.last_second[i])||
                    !cmd.add("connection_bandwidth_"+std::string(direction)+"_last_minute_"+std::string(kinds[i]),d.last_minute[i]))return false;
            }
            return true;
        };
        if(!lane("sent",s->sent)||!lane("received",s->received))return {};
        if(measured_loss){
            constexpr std::array<std::string_view,4> names{"speech","keepalive","control","total"};
            for(std::size_t i=0;i<names.size();++i){
                auto n=(*measured_loss)[i];if(!std::isfinite(n)||n<0.||n>100.)return {};
                if(!cmd.add("connection_server2client_packetloss_"+std::string(names[i]),n))return {};
            }
        }
        return cmd.serialize();
    }
};
}
