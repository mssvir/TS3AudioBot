// Licensed under the Open Software License v. 3.0.
#include "mssv/ts_replay_window.h"
#include <iostream>
#include <stdexcept>
#include <algorithm>
#include <random>
#include <set>
namespace {
using namespace mssv::ts;
void expect(bool v,const char* m){if(!v)throw std::runtime_error(m);}
// Independent ordered-set model: no bit shifting, no reuse of production
// sequence arithmetic. Fixed seed and bounded trials make failures reproducible.
template<std::size_t Width>
void differential()
{
    AuthenticatedReplayWindow<Width> window;
    using S=typename AuthenticatedReplayWindow<Width>::Status;
    std::set<std::uint64_t> seen;
    std::uint64_t highest=0;
    std::mt19937_64 random(0x4d535356ULL+Width);
    constexpr std::uint64_t max_seq=(std::uint64_t{1}<<48)-1;
    for(std::size_t i=0;i<4096;++i){
        if(i%1024==0){window.reset();seen.clear();highest=0;}
        const auto center=seen.empty()?(i<2048?65530:max_seq-65536):highest;
        std::uint64_t value=center;
        switch(random()%6){
        case 0: value=center+std::min<std::uint64_t>(1+random()%Width,max_seq-center);break;
        case 1: value=center-std::min<std::uint64_t>(center,random()%Width);break;
        case 2: value=center-std::min<std::uint64_t>(center,Width);break;
        case 3: value=center+std::min<std::uint64_t>(Width,max_seq-center);break;
        case 4: if(!seen.empty())value=*seen.begin();break;
        default: break;
        }
        const Sequence seq{static_cast<std::uint16_t>(value%65536),
            static_cast<std::uint32_t>(value/65536)};
        const auto expected=!seen.empty()&&value<=highest&&highest-value>=Width?S::too_old:
            seen.contains(value)?S::duplicate:S::fresh;
        const auto check_highest=[&]{
            const auto actual=window.highest();
            expect(actual.has_value()==!seen.empty(),"model highest presence");
            if(actual)expect(std::uint64_t{actual->generation}*65536+actual->id==highest,
                "model highest value");
        };
        expect(window.classify(seq)==expected,"model classification");
        check_highest(); // a probe must not mutate replay state
        if(random()%4!=0){
            expect(window.commit_authenticated(seq)==expected,"model commit");
            if(expected==S::fresh){
                if(seen.empty()||value>highest)highest=value;
                seen.insert(value);
                while(!seen.empty()&&highest-*seen.begin()>=Width)seen.erase(seen.begin());
            }
            check_highest();
            expect(window.classify(seq)==(expected==S::fresh?S::duplicate:expected),
                "model post-commit classification");
        }
    }
}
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
int main(){try{exercise();differential<1>();differential<7>();differential<64>();differential<65>();differential<128>();differential<32768>();std::cout<<"mssv replay window tests: ok\n";return 0;}
catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
