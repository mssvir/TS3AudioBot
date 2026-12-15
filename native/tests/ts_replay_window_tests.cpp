// Licensed under the Open Software License v. 3.0.
#include "mssv/ts_replay_window.h"
#include <iostream>
#include <stdexcept>
namespace {
using namespace mssv::ts;
void expect(bool v,const char* m){if(!v)throw std::runtime_error(m);}
void exercise()
{
    AuthenticatedReplayWindow<8> window;
    using S=AuthenticatedReplayWindow<8>::Status;
    expect(!window.highest()&&window.classify({65535,0})==S::fresh&&!window.highest(),
        "candidate is read-only");
    expect(window.commit_authenticated({65535,0})==S::fresh&&
        window.commit_authenticated({65535,0})==S::duplicate,"duplicate");
    expect(window.commit_authenticated({1,1})==S::fresh&&window.highest()->generation==1,
        "generation rollover");
    expect(window.commit_authenticated({0,1})==S::fresh&&
        window.commit_authenticated({0,1})==S::duplicate,"reordered");
    expect(window.classify({65535,0})==S::duplicate,"previous generation retained");
    expect(window.commit_authenticated({65530,0})==S::fresh&&
        window.commit_authenticated({65529,0})==S::too_old,"exact window boundary");
    expect(window.classify({100,1})==S::fresh&&window.highest()->id==1,
        "unauthenticated probe cannot move window");
    expect(window.commit_authenticated({100,1})==S::fresh&&
        window.classify({1,1})==S::too_old,"large authenticated advance");
    expect(window.commit_authenticated({65535,0xffffffffu})==S::fresh&&
        window.commit_authenticated({0,0})==S::too_old&&
        window.commit_authenticated({65535,0xffffffffu})==S::duplicate,"no 48-bit wrap");
    window.reset();
    expect(!window.highest()&&window.commit_authenticated({0,0})==S::fresh,"new session reset");
    AuthenticatedReplayWindow<1> single;
    using One=AuthenticatedReplayWindow<1>::Status;
    expect(single.commit_authenticated({1,0})==One::fresh&&
        single.commit_authenticated({2,0})==One::fresh&&
        single.classify({1,0})==One::too_old,"one element width");
}
}
int main(){try{exercise();std::cout<<"mssv replay window tests: ok\n";return 0;}
catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
