// Licensed under the Open Software License v. 3.0.
#include "mssv/ts_init_state.h"
#include <iostream>
#include <stdexcept>
namespace {
using namespace mssv::ts;
using namespace std::chrono_literals;
void expect(bool v,const char* m){if(!v)throw std::runtime_error(m);}
void exercise()
{
    InitState state;
    using P=InitPhase;using I=InitInput;
    const InitState::Time start{};
    const auto deadline=start+10s;
    std::array<std::uint8_t,21> echo{};echo[0]=1;echo.back()=7;
    std::array<std::uint8_t,init_challenge_size> challenge{};
    challenge[0]=3;challenge[64]=3;challenge[128]=17;challenge[132]=3;
    challenge.back()=0xab;
    expect(!state.begin(1,2,start,start)&&state.phase()==P::idle,"invalid deadline");
    expect(state.begin(1,2,start,deadline)&&state.phase()==P::waiting_echo&&
        state.outbound().size()==21,"begin step0");
    expect(!state.begin(2,3,start,deadline),"no implicit replacement");
    expect(state.receive(challenge,start+1s)==I::ignored&&state.phase()==P::waiting_echo,
        "reject out-of-phase challenge");
    expect(state.receive(echo,start+2s)==I::accepted&&state.phase()==P::waiting_challenge&&
        state.outbound().size()==25&&state.outbound().back()==7,"step2");
    expect(state.receive(echo,start+2s)==I::ignored&&state.outbound().size()==25,
        "duplicate echo retains exact reply");
    expect(state.receive(challenge,start+3s)==I::accepted&&state.phase()==P::solving&&
        state.outbound().empty(),"capture challenge");
    expect(state.advance(1,start+4s).remaining==2,"partial solve");
    auto replacement=challenge;replacement[64]=4;replacement.back()=0xff;
    expect(state.receive(replacement,start+4s)==I::ignored,"cannot replace active puzzle");
    std::stop_source stop;stop.request_stop();
    expect(state.advance(2,start+4s,stop.get_token()).status==ChallengeStatus::cancelled&&
        state.phase()==P::solving,"cooperative cancellation");
    expect(state.advance(2,start+5s).status==ChallengeStatus::complete&&
        state.phase()==P::solution_ready,"resume captured puzzle");
    expect(!state.prepare_reply({},start+5s)&&state.phase()==P::solution_ready,"reject empty command");
    const std::array<std::uint8_t,3> cmd{'a','b','c'};
    expect(state.prepare_reply(cmd,start+6s)&&state.phase()==P::reply_ready&&
        state.outbound().size()==304&&state.outbound()[236]==0xab&&
        state.outbound()[300]==16,"reply binds captured challenge and solution");
    expect(!state.prepare_reply(cmd,start+6s),"one reply only");
    expect(!state.check_time(deadline)&&state.phase()==P::expired&&state.outbound().empty(),
        "deadline clears cached reply");
    state.reset();
    expect(state.begin(1,3,start,deadline),"explicit reset");
    const std::array<std::uint8_t,1> restart{0x7f};
    expect(state.receive(restart,start)==I::restart&&state.phase()==P::restart_requested&&
        state.outbound().empty(),"restart requires owner policy");
    state.reset();expect(state.begin(1,4,start,deadline),"restart explicitly");
    const std::array<std::uint8_t,5> error{1,1,2,3,4};
    expect(state.receive(error,start)==I::server_error&&state.error_code()==0x01020304,
        "server error terminal");
    state.reset();expect(!state.error_code()&&state.begin(1,5,start,deadline),"reset clears error");
    expect(!state.check_time(start-1s)&&state.phase()==P::failed,"clock rollback fails");
}
}
int main(){try{exercise();std::cout<<"mssv init state tests: ok\n";return 0;}
catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
