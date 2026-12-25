// Licensed under the Open Software License v. 3.0.
#include "mssv/ts_init_payload.h"
#include <iostream>
#include <stdexcept>
namespace {
using namespace mssv::ts;
void expect(bool v,const char* m){if(!v)throw std::runtime_error(m);}
void exercise()
{
    const auto initial=build_init_step0(0x12345678,0x01020304);
    expect(init_detail::get32(initial.data())==init_version&&initial[4]==0&&
        init_detail::get32(initial.data()+5)==0x12345678&&
        init_detail::get32(initial.data()+9)==0x01020304&&
        std::all_of(initial.begin()+13,initial.end(),[](auto b){return b==0;}),"step0 layout");
    std::array<std::uint8_t,21> echo{};echo[0]=1;
    for(std::size_t i=1;i<echo.size();++i)echo[i]=static_cast<std::uint8_t>(i);
    auto step2=build_init_step2(echo);
    expect(step2&&(*step2)[4]==2&&std::equal(echo.begin()+1,echo.end(),step2->begin()+5),
        "step2 echoes exactly");
    expect(!build_init_step2(std::span{echo}.first(20)),"truncated echo");
    const auto echoed=parse_init_server_payload(echo);
    expect(echoed&&echoed->kind==InitServerKind::echo,"echo shape");
    const std::array<std::uint8_t,5> err{1,1,2,3,4};
    const auto error=parse_init_server_payload(err);
    expect(error&&error->kind==InitServerKind::error&&init_error_code(err)==0x01020304,"error code");
    const std::array<std::uint8_t,1> restart{0x7f};
    const std::array<std::uint8_t,2> bad_restart{0x7f,0};
    expect(parse_init_server_payload(restart)->kind==InitServerKind::restart&&
        !parse_init_server_payload(bad_restart),"bounded restart shape");
    std::array<std::uint8_t,init_challenge_size> challenge{};
    challenge[0]=3;challenge[64]=3;challenge[128]=17;challenge[132]=3;
    challenge.back()=0xab;
    const auto c=parse_init_challenge(challenge);
    expect(c&&c->x.back()==3&&c->modulus.back()==17&&c->level==3,"challenge operands");
    InitChallenge solver;
    expect(solver.start(c->x,c->modulus,c->level)&&solver.advance(3).status==ChallengeStatus::complete,
        "bounded solver integration");
    ChallengeInteger y{};expect(solver.solution(y)&&y.back()==16,"known solution");
    const std::array<std::uint8_t,3> cmd{'a','b','c'};
    std::array<std::uint8_t,init_client_payload_limit> output{};output.fill(0x55);
    const auto n=build_init_step4(challenge,y,cmd,output);
    expect(n&&*n==304&&output[4]==4&&
        std::equal(challenge.begin()+1,challenge.end(),output.begin()+5)&&
        std::equal(y.begin(),y.end(),output.begin()+237)&&
        std::equal(cmd.begin(),cmd.end(),output.begin()+301),"step4 exact layout");
    const auto canary=output;
    expect(!build_init_step4(challenge,y,std::span{output}.first(3),output)&&output==canary,
        "overlapping command rejected atomically");
    std::array<std::uint8_t,init_client_payload_limit> alias{};
    std::copy(challenge.begin(),challenge.end(),alias.begin());
    const auto saved=alias;
    expect(!build_init_step4(std::span{alias}.first(challenge.size()),y,cmd,alias)&&alias==saved,
        "overlapping challenge rejected atomically");
    std::array<std::uint8_t,init_client_payload_limit+3> adjacent{};
    std::copy(cmd.begin(),cmd.end(),adjacent.begin()+304);
    expect(build_init_step4(challenge,y,std::span{adjacent}.subspan(304,3),adjacent)==304,
        "adjacent command accepted");
    expect(!build_init_step4(challenge,y,cmd,std::span{output}.first(303))&&output==canary,
        "short output atomic");
    auto bad=challenge;bad[129]=0xff;
    expect(!parse_init_challenge(bad)&&!build_init_step4(bad,y,cmd,output)&&output==canary,
        "negative level");
    bad=challenge;bad[128]=0;
    expect(!parse_init_challenge(bad),"zero modulus");
    auto invalid_y=y;invalid_y.back()=17;
    expect(!build_init_step4(challenge,invalid_y,cmd,output),"nonreduced result");
    std::array<std::uint8_t,init_client_payload_limit-init_reply_prefix_size> max_command{};
    max_command.fill('a');
    expect(build_init_step4(challenge,y,max_command,output)==output.size(),"maximum send payload");
    std::array<std::uint8_t,init_client_payload_limit-init_reply_prefix_size+1> oversize{};
    oversize.fill('a');
    expect(!build_init_step4(challenge,y,oversize,output),"oversize command");
    for(std::size_t i=0;i<challenge.size();++i)
        expect(!parse_init_challenge(std::span{challenge}.first(i)),"all truncated challenges");
}
}
int main(){try{exercise();std::cout<<"mssv init payload tests: ok\n";return 0;}
catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
