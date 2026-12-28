// Licensed under the Open Software License v. 3.0.
#pragma once
#include <cstdint>
#include <limits>
#include <optional>
namespace mssv {
// Serialized owner for asynchronous resolver, HTTP and decoder completions.
// A stopped/replaced stream never regains publication authority. Resources
// are retired by their owner; the generation gate itself never owns sockets.
class StreamGeneration final {
public:
    using Token=std::uint64_t;
    enum class Phase { idle,pending,active,ended,failed };
    [[nodiscard]] std::optional<Token> begin() noexcept {
        if(generation_==std::numeric_limits<Token>::max())return {};
        ++generation_;phase_=Phase::pending;return generation_;
    }
    [[nodiscard]] bool publish(Token token) noexcept {
        if(!current(token)||phase_!=Phase::pending)return false;
        phase_=Phase::active;return true;
    }
    [[nodiscard]] bool complete(Token token,bool success) noexcept {
        if(!current(token)||(phase_!=Phase::active&&phase_!=Phase::pending))return false;
        phase_=success?Phase::ended:Phase::failed;return true;
    }
    [[nodiscard]] bool stop(Token token) noexcept {
        if(!current(token)||phase_==Phase::idle)return false;
        phase_=Phase::idle;return true;
    }
    [[nodiscard]] bool current(Token token)const noexcept{return token!=0&&generation_==token&&phase_!=Phase::idle;}
    [[nodiscard]] Phase phase()const noexcept{return phase_;}
private:
    Token generation_=0;Phase phase_=Phase::idle;
};
}
