#include "mssv/playlist_shuffle.h"
#include <array>
#include <cassert>
#include <iostream>
#include <limits>
#include <set>
using mssv::PlaylistShuffle;
int main(){
    PlaylistShuffle s;assert(s.index()==-1);assert(s.step(true)==false);
    assert(!s.set_length(1001));assert(!s.set_length(-1));
    assert(s.set_length(5));s.set_seed(0);assert(s.set_index(1));
    // For 3 bits, first maximal even-popcount Galois mask is 5:
    // 1 -> 5 -> 7 -> 6 -> 3 -> 4 -> 2 -> 1, skipping > length.
    const std::array<int,5> expected{0,3,4,2,1};
    for(int i:expected){auto result=s.step(true);assert(result.has_value());assert(s.index()==i);assert(*result==(i==1));}
    for(auto it=expected.rbegin()+1;it!=expected.rend();++it){assert(s.step(false).has_value());assert(s.index()==*it);}
    for(int n:{1,2,3,7,31,1000})for(int seed:{0,17,-9,std::numeric_limits<int>::max(),std::numeric_limits<int>::min()}){
        PlaylistShuffle a;assert(a.set_length(n));a.set_seed(seed);
        // Choose a nonzero underlying register unless length is one.
        if(n>1&&seed>=-9&&seed<=17)assert(a.set_index((seed%n+n+1)%n));
        for(int i=0;i<2*n+2;++i){assert(a.step(true).has_value());assert(a.index()>=0&&a.index()<n);}
    }
    // Legacy explicit zero register stays zero, not a new shuffle sequence.
    PlaylistShuffle zero;assert(zero.set_length(5));assert(zero.set_index(0));assert(zero.step(true)==true);assert(zero.index()==0);
    std::cout<<"NATIVE_PLAYLIST_SHUFFLE_PASS\n";
}
