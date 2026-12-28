// Licensed under the Open Software License v. 3.0.
#include "mssv/native_cache.h"
#include <cassert>
#include <iostream>
#include <string>
using namespace mssv;
using namespace std::chrono_literals;
int main() {
    NativeLruCache<int,std::string> lru(2);
    lru.set(1,"a"); lru.set(2,"b"); assert(lru.get(1)=="a");
    lru.set(3,"c"); assert(!lru.get(2) && lru.get(1)=="a");
    assert(lru.remove(1) && !lru.remove(1));
    lru.set(1,"new"); lru.set(4,"d");
    assert(lru.get(1)=="new" && !lru.get(3) && lru.size()==2);
    lru.set(1,"updated"); assert(lru.get(1)=="updated");
    lru.clear(); assert(lru.size()==0 && !lru.get(1));
    NativeLruCache<int,int> zero(0); zero.set(1,1); assert(!zero.get(1));
    using Clock=std::chrono::steady_clock;
    const Clock::time_point t{};
    NativeTimedCache<int,int> timed(2,3s);
    assert(timed.set(1,10,t) && timed.set(2,20,t));
    assert(!timed.set(3,30,t+3s)); // exact timeout boundary still valid
    assert(timed.get(1,t+3s)==10);
    assert(timed.set(1,11,t+3s));
    assert(timed.set(3,30,t+4s) && !timed.get(2,t+4s));
    assert(timed.get(1,t+4s)==11 && timed.get(3,t+4s)==30);
    assert(!timed.get(1,t+7s));
    timed.clear(); assert(!timed.get(3,t+4s));
    NativeTimedCache<int,int> disabled(0); assert(!disabled.set(1,1,t));
    std::cout<<"NATIVE_CACHE_PASS\n";
}
