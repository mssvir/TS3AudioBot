// Licensed under the Open Software License v. 3.0.
#include "mssv/ts_init_challenge.h"
#include <iostream>
#include <stdexcept>
namespace {
using namespace mssv::ts;
void expect(bool v,const char* m){if(!v)throw std::runtime_error(m);}
void exercise()
{
    InitChallenge puzzle;
    ChallengeInteger x{},n{},out{};
    x.back()=3;n.back()=17;
    using S=ChallengeStatus;
    expect(!puzzle.solution(out)&&puzzle.status()==S::idle,"idle");
    expect(puzzle.start(x,n,0)&&puzzle.solution(out)&&out==x,"level zero");
    expect(puzzle.start(x,n,3),"start level three");
    expect(!puzzle.solution(out)&&out==ChallengeInteger{},"no incomplete result");
    auto r=puzzle.advance(0);
    expect(r.status==S::pending&&r.remaining==3&&r.steps==0,"zero budget");
    r=puzzle.advance(InitChallenge::max_steps_per_call+1);
    expect(r.status==S::invalid&&r.remaining==3&&puzzle.status()==S::pending,"reject oversized budget");
    r=puzzle.advance(1);
    expect(r.status==S::pending&&r.remaining==2&&r.steps==1,"first squaring");
    std::stop_source stop;stop.request_stop();
    r=puzzle.advance(2,stop.get_token());
    expect(r.status==S::cancelled&&r.remaining==2&&r.steps==0,"cancel preserves state");
    r=puzzle.advance(2);
    ChallengeInteger expected{};expected.back()=16; // 3^8 mod 17
    expect(r.status==S::complete&&r.remaining==0&&r.steps==2&&
        puzzle.solution(out)&&out==expected,"resume exact result");
    expect(puzzle.advance(1).steps==0,"complete is stable");
    x.back()=255;
    expect(puzzle.start(x,n,0)&&puzzle.solution(out)&&out==ChallengeInteger{},"reduce base");
    n.back()=1;
    expect(puzzle.start(x,n,10)&&puzzle.advance(10).status==S::complete&&
        puzzle.solution(out)&&out==ChallengeInteger{},"managed modulus-one dummy");
    n.fill(0);
    expect(!puzzle.start(x,n,1)&&puzzle.status()==S::invalid&&!puzzle.solution(out),"zero modulus");
    n.back()=17;
    expect(!puzzle.start(x,n,-1)&&!puzzle.start(x,n,1000001),"level limits");
    expect(puzzle.start(x,n,1000000)&&puzzle.advance(1).remaining==999999,"max level starts bounded");
    puzzle.reset();expect(puzzle.status()==S::idle&&!puzzle.solution(out),"reset incomplete work");
    // All 64 operand bytes matter, including the unsigned high bit.
    x.fill(0xff);n.fill(0xff);n.back()=0xfe;
    expected.fill(0);expected.back()=1;
    expect(puzzle.start(x,n,1)&&puzzle.advance(1).status==S::complete&&
        puzzle.solution(out)&&out==expected,"full-width unsigned modulus");
}
}
int main()
{
    try{exercise();std::cout<<"mssv init challenge tests: ok\n";return 0;}
    catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
}
